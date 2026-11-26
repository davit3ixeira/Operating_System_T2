#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <errno.h>
#include <sys/wait.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include <sys/stat.h>
#include "constants.h"
#include "memoria.h"

typedef struct {
    int v[NUM_APPS], n;
} Fila;

typedef struct {
    int estado, pc, mem, dev, op, pagina, acessos[2][3];
} PCB;

static pid_t pids[NUM_APPS], pid_irq;
static int rodando[NUM_APPS], terminou[NUM_APPS], resp_fd[NUM_APPS];
static PCB pcb[NUM_APPS];
static Registradores *regs;
static int shmid;
static Fila prontos, fila_dev[2];
static int atual = -1, finalizados = 0;
static int max_iter = MAX_PADRAO, tick_ms = TICK_MS_PADRAO;
static volatile int pedido_pausa = 0, pedido_fim = 0;

static void fila_por(Fila *f, int p)
{
    f->v[f->n++] = p;
}

static int fila_pos(Fila *f, int p)
{
    for (int i = 0; i < f->n; i++)
        if (f->v[i] == p)
            return i + 1;
    return 0;
}

static void fila_remover(Fila *f, int p)
{
    int i = fila_pos(f, p);
    if (i == 0)
        return;
    for (; i < f->n; i++)
        f->v[i - 1] = f->v[i];
    f->n--;
}

static int fila_tirar(Fila *f)
{
    int p = f->v[0];
    fila_remover(f, p);
    return p;
}

static void parar(int p)
{
    int status = 0;
    if (!rodando[p])
        return;
    kill(pids[p], SIGSTOP);
    while (waitpid(pids[p], &status, WUNTRACED) < 0 && errno == EINTR)
        ;
    if (!WIFSTOPPED(status))
        terminou[p] = 1;
    rodando[p] = 0;
    pcb[p].pc = regs[p].pc;
    pcb[p].mem = regs[p].mem;
}

static void continuar(int p)
{
    if (terminou[p])
        return;
    regs[p].pc = pcb[p].pc;
    regs[p].mem = pcb[p].mem;
    rodando[p] = 1;
    kill(pids[p], SIGCONT);
}

static void tornar_pronto(int p)
{
    pcb[p].estado = PRONTO;
    if (!fila_pos(&prontos, p))
        fila_por(&prontos, p);
}

static void escalonar(void)
{
    if (atual >= 0 || prontos.n == 0)
        return;
    atual = fila_tirar(&prontos);
    pcb[atual].estado = EXECUTANDO;
    continuar(atual);
    printf("A%d executando (PC=%d)\n", atual + 1, pcb[atual].pc);
}

static void bloquear(int p, int dev)
{
    parar(p);
    fila_remover(&prontos, p);
    pcb[p].estado = BLOQUEADO;
    pcb[p].dev = dev;
    if (p == atual)
        atual = -1;
}

static void desbloquear(int p)
{
    int ok = 0;
    if (write(resp_fd[p], &ok, sizeof ok) < 0)
        perror("write");
    pcb[p].dev = DEV_NENHUM;
    tornar_pronto(p);
}

static void tratar_irq(Msg *m)
{
    for (int d = DEV_D1; d <= DEV_D2; d++) {
        if (m->irq[d + 1] && fila_dev[d].n) {
            int p = fila_tirar(&fila_dev[d]);
            printf("IRQ%d: %s concluiu a operacao %s de A%d\n", d + 1, nome_dev(d), nome_op(pcb[p].op), p + 1);
            desbloquear(p);
        }
    }
    if (m->irq[3]) {
        int p = mem_irq3();
        if (p >= 0)
            desbloquear(p);
    }
    if (m->irq[0]) {
        mem_relogio();
        if (atual >= 0 && prontos.n) {
            int p = atual;
            parar(p);
            atual = -1;
            tornar_pronto(p);
            printf("IRQ0: fim da fatia de A%d (PC=%d)\n", p + 1, pcb[p].pc);
        }
    }
}

static void tratar_syscall(Msg *m)
{
    int p = m->origem - 1;
    pcb[p].pc = m->pc;
    bloquear(p, m->dev);
    pcb[p].op = m->op;
    pcb[p].acessos[m->dev][m->op]++;
    fila_por(&fila_dev[m->dev], p);
    printf("A%d syscall(%s,%s) PC=%d -> bloqueado\n", p + 1, nome_dev(m->dev), nome_op(m->op), m->pc);
}

static void tratar_access(Msg *m)
{
    int p = m->origem - 1;
    int estava_na_cpu = p == atual;

    pcb[p].pc = m->pc;
    pcb[p].mem = m->mem;
    parar(p);

    int r = mem_acessar(p, m->mem, m->op, m->pc);
    if (r == MEM_FAULT_SWAP) {
        bloquear(p, DEV_SWAP);
        pcb[p].op = m->op;
        pcb[p].pagina = m->mem;
    } else {
        if (write(resp_fd[p], &r, sizeof r) < 0)
            perror("write");
        if (estava_na_cpu)
            continuar(p);
    }
}

static void tratar_fim(Msg *m)
{
    int p = m->origem - 1;
    if (!terminou[p]) {
        kill(pids[p], SIGCONT);
        waitpid(pids[p], NULL, 0);
        terminou[p] = 1;
    }
    rodando[p] = 0;
    fila_remover(&prontos, p);
    pcb[p].estado = TERMINADO;
    pcb[p].pc = m->pc;
    printf("A%d terminou (PC=%d), %d quadros liberados\n", p + 1, m->pc, mem_quadros_de(p));
    mem_liberar_processo(p);
    finalizados++;
    if (p == atual)
        atual = -1;
}

static void imprimir_estado(const char *titulo)
{
    const char *estados[] = {"PRONTO", "EXECUTANDO", "BLOQUEADO", "TERMINADO"};
    int total_pf = 0, total_suja = 0;

    printf("\n================ %s | algoritmo %s | MAX=%d ================\n",
           titulo, mem_nome_algoritmo(), max_iter);
    printf("Proc  Estado      PC     mem  Situacao                           D1 R/W/X   D2 R/W/X\n");
    for (int p = 0; p < NUM_APPS; p++) {
        PCB *c = &pcb[p];
        char sit[64] = "", mem[8] = "-";
        if (c->mem >= 0)
            sprintf(mem, "m%02d", c->mem);
        if (c->estado == EXECUTANDO)
            sprintf(sit, "na CPU");
        else if (c->estado == BLOQUEADO && c->dev == DEV_SWAP)
            sprintf(sit, "SWAP: fault m%02d (%s), %d. na fila", c->pagina, nome_op(c->op), mem_posicao_swap(p));
        else if (c->estado == BLOQUEADO)
            sprintf(sit, "%s: operacao %s, %d. na fila", nome_dev(c->dev), nome_op(c->op),
                    fila_pos(&fila_dev[c->dev], p));
        else if (c->estado == PRONTO)
            sprintf(sit, "%d. na fila de prontos", fila_pos(&prontos, p));
        printf("A%d    %-10s  %-5d  %-3s  %-33s  %2d/%2d/%2d   %2d/%2d/%2d\n", p + 1,
               estados[c->estado], c->pc, mem, sit, c->acessos[0][0], c->acessos[0][1],
               c->acessos[0][2], c->acessos[1][0], c->acessos[1][1], c->acessos[1][2]);
    }

    printf("\nProc  access()  hits  page faults  (quadro livre / 1 IRQ3 limpa / 2 IRQ3 suja)\n");
    for (int p = 0; p < NUM_APPS; p++) {
        EstatMem e = mem_estatisticas(p);
        printf("A%d    %8d  %4d  %11d  (%d / %d / %d)\n", p + 1, e.acessos, e.hits,
               e.page_faults, e.faults_livre, e.faults_limpa, e.faults_suja);
        total_pf += e.page_faults;
        total_suja += e.faults_suja;
    }
    printf("Total de page faults: %d, dos quais %d precisaram salvar a pagina substituida (2 IRQ3)\n\n",
           total_pf, total_suja);

    const char *nomes[] = {"Prontos", "D1", "D2"};
    Fila *filas[] = {&prontos, &fila_dev[0], &fila_dev[1]};
    for (int i = 0; i < 3; i++) {
        printf("%s:", nomes[i]);
        if (filas[i]->n == 0)
            printf(" vazia");
        for (int j = 0; j < filas[i]->n; j++)
            printf(" A%d", filas[i]->v[j] + 1);
        printf("\n");
    }
    mem_imprimir(stdout);
    fflush(stdout);
}

static void trata_ctrl_z(int sinal)
{
    (void)sinal;
    pedido_pausa = 1;
}

static void trata_fim(int sinal)
{
    pedido_fim = sinal;
}

static void pausar_simulacao(void)
{
    kill(pid_irq, SIGSTOP);
    if (atual >= 0)
        parar(atual);
    imprimir_estado("PAUSADO (Ctrl+Z)");
    printf("\nSimulacao pausada. Ctrl+Z continua, Ctrl+C encerra.\n");
    fflush(stdout);

    pedido_pausa = 0;
    while (!pedido_pausa && !pedido_fim)
        pause();
    pedido_pausa = 0;
    if (pedido_fim)
        return;

    printf("\nSimulacao retomada.\n");
    kill(pid_irq, SIGCONT);
    if (atual >= 0)
        continuar(atual);
}

static void criar_processos(int fd[2], int resp[NUM_APPS][2])
{
    char s_msg[16], s_resp[16], s_shm[16], s_max[16], s_tick[16], prog[8];
    sprintf(s_msg, "%d", fd[1]);
    sprintf(s_shm, "%d", shmid);
    sprintf(s_max, "%d", max_iter);
    sprintf(s_tick, "%d", tick_ms);

    for (int i = 0; i < NUM_APPS; i++) {
        pids[i] = fork();
        if (pids[i] == 0) {
            close(fd[0]);
            for (int j = 0; j < NUM_APPS; j++) {
                close(resp[j][1]);
                if (j != i)
                    close(resp[j][0]);
            }
            signal(SIGINT, SIG_IGN);
            signal(SIGTSTP, SIG_IGN);
            raise(SIGSTOP);
            sprintf(s_resp, "%d", resp[i][0]);
            sprintf(prog, "./a%d", i + 1);
            execl(prog, prog + 2, s_msg, s_resp, s_shm, s_max, s_tick, NULL);
            perror("execl");
            exit(1);
        }
        close(resp[i][0]);
        resp_fd[i] = resp[i][1];
        waitpid(pids[i], NULL, WUNTRACED);
    }

    pid_irq = fork();
    if (pid_irq == 0) {
        close(fd[0]);
        for (int j = 0; j < NUM_APPS; j++)
            close(resp[j][1]);
        signal(SIGINT, SIG_IGN);
        signal(SIGTSTP, SIG_IGN);
        execl("./interControllerSim", "interControllerSim", s_msg, s_tick, NULL);
        perror("execl");
        exit(1);
    }
    close(fd[1]);
}

static void finalizar(void)
{
    kill(pid_irq, SIGKILL);
    waitpid(pid_irq, NULL, 0);
    for (int p = 0; p < NUM_APPS; p++) {
        if (!terminou[p]) {
            kill(pids[p], SIGKILL);
            waitpid(pids[p], NULL, 0);
        }
    }
    imprimir_estado(pedido_fim ? "SIMULACAO INTERROMPIDA" : "ESTADO FINAL");
    shmdt(regs);
    shmctl(shmid, IPC_RMID, NULL);
    printf("\nKernelSim encerrado.\n");
}

int main(int argc, char *argv[])
{
    int fd[2], resp[NUM_APPS][2];
    Msg msg;

    mem_inicializar(argc > 1 && strcmp(argv[1], "local") == 0 ? ALG_LOCAL : ALG_GLOBAL, 1);
    if (argc > 2)
        max_iter = atoi(argv[2]);
    if (argc > 3)
        tick_ms = atoi(argv[3]);

    shmid = shmget(IPC_PRIVATE, NUM_APPS * sizeof(Registradores), IPC_CREAT | S_IRUSR | S_IWUSR);
    regs = (Registradores *)shmat(shmid, 0, 0);
    if (pipe(fd) < 0) {
        puts("Erro ao abrir os pipes");
        exit(-1);
    }
    for (int p = 0; p < NUM_APPS; p++) {
        if (pipe(resp[p]) < 0) {
            puts("Erro ao abrir os pipes");
            exit(-1);
        }
        memset(&pcb[p], 0, sizeof pcb[p]);
        pcb[p].mem = pcb[p].pagina = -1;
        pcb[p].dev = DEV_NENHUM;
        regs[p].pc = 0;
        regs[p].mem = -1;
        fila_por(&prontos, p);
    }

    criar_processos(fd, resp);
    signal(SIGTSTP, trata_ctrl_z);
    signal(SIGINT, trata_fim);
    signal(SIGTERM, trata_fim);
    signal(SIGPIPE, SIG_IGN);

    printf("KernelSim (PID %d) | algoritmo %s | MAX=%d | tick=%d ms\n", getpid(),
           mem_nome_algoritmo(), max_iter, tick_ms);
    printf("Ctrl+Z pausa e mostra o estado (outro Ctrl+Z continua) | Ctrl+C encerra\n\n");
    escalonar();

    while (finalizados < NUM_APPS && !pedido_fim) {
        if (pedido_pausa) {
            pausar_simulacao();
            continue;
        }
        ssize_t n = read(fd[0], &msg, sizeof msg);
        if (n < 0 && errno == EINTR)
            continue;
        if (n != (ssize_t)sizeof msg)
            break;

        if (msg.tipo == MSG_IRQ)
            tratar_irq(&msg);
        else if (msg.tipo == MSG_SYSCALL)
            tratar_syscall(&msg);
        else if (msg.tipo == MSG_ACCESS)
            tratar_access(&msg);
        else if (msg.tipo == MSG_FIM)
            tratar_fim(&msg);

        escalonar();
    }

    finalizar();
    return 0;
}
