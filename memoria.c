#include <stdio.h>
#include <string.h>
#include "memoria.h"

typedef struct {
    int proc, pagina, em_transito;
} Quadro;

typedef struct {
    int proc, pagina, frame, op, pc, contador;
} PedidoSwap;

static Quadro RAM[NUM_QUADROS];
static int RAM_free[NUM_QUADROS];
static EntradaTP TP[NUM_APPS][NUM_PAGINAS];
static PedidoSwap Sw_Queue[NUM_APPS];
static int sw_inicio, sw_tamanho;

static int algoritmo_atual, verboso;
static int (*substitute)(int proc);
static int quadros_de[NUM_APPS], ativo[NUM_APPS];
static EstatMem estat[NUM_APPS];
static long relogio;

static void sw_inserir(PedidoSwap p)
{
    Sw_Queue[(sw_inicio + sw_tamanho++) % NUM_APPS] = p;
}

static PedidoSwap sw_retirar(void)
{
    PedidoSwap p = Sw_Queue[sw_inicio];
    sw_inicio = (sw_inicio + 1) % NUM_APPS;
    sw_tamanho--;
    return p;
}

static void ocupar(int f, int proc, int pagina, int em_transito)
{
    RAM_free[f] = 0;
    RAM[f] = (Quadro){proc, pagina, em_transito};
    quadros_de[proc]++;
}

static void liberar(int f)
{
    quadros_de[RAM[f].proc]--;
    RAM_free[f] = 1;
    RAM[f] = (Quadro){-1, -1, 0};
}

static int escolher_vitima(int somente_proc)
{
    int melhor = -1, melhor_classe = 4;
    long melhor_tempo = 0;

    for (int f = 0; f < NUM_QUADROS; f++) {
        if (RAM_free[f] || RAM[f].em_transito || (somente_proc >= 0 && RAM[f].proc != somente_proc))
            continue;
        EntradaTP *e = &TP[RAM[f].proc][RAM[f].pagina];
        int classe = 2 * e->referenced + e->modify;
        long tempo = somente_proc >= 0 ? e->when : e->instante;
        if (melhor < 0 || classe < melhor_classe || (classe == melhor_classe && tempo < melhor_tempo)) {
            melhor = f;
            melhor_classe = classe;
            melhor_tempo = tempo;
        }
    }
    return melhor;
}

int local_substitute(int proc)
{
    return escolher_vitima(proc);
}

int global_substitute(int proc)
{
    (void)proc;
    return escolher_vitima(-1);
}

void mem_inicializar(int algoritmo, int v)
{
    algoritmo_atual = algoritmo;
    verboso = v;
    substitute = algoritmo == ALG_LOCAL ? local_substitute : global_substitute;
    memset(TP, 0, sizeof TP);
    memset(estat, 0, sizeof estat);
    for (int f = 0; f < NUM_QUADROS; f++) {
        RAM_free[f] = 1;
        RAM[f] = (Quadro){-1, -1, 0};
    }
    for (int p = 0; p < NUM_APPS; p++) {
        for (int pag = 0; pag < NUM_PAGINAS; pag++)
            TP[p][pag].frame = -1;
        quadros_de[p] = 0;
        ativo[p] = 1;
    }
    sw_inicio = sw_tamanho = 0;
    relogio = 0;
}

const char *mem_nome_algoritmo(void)
{
    return algoritmo_atual == ALG_LOCAL ? "LOCAL" : "GLOBAL";
}

int mem_acessar(int proc, int pagina, int op, int pc)
{
    EntradaTP *e = &TP[proc][pagina];
    EstatMem *s = &estat[proc];
    int f = -1;

    relogio++;
    s->acessos++;

    if (e->valid) {
        s->hits++;
        e->referenced = 1;
        e->when = pc;
        e->instante = relogio;
        if (op == OP_W)
            e->modify = 1;
        if (verboso)
            printf("A%d access(m%02d,%s) PC=%d: HIT em q%02d\n", proc + 1, pagina, nome_op(op), pc, e->frame);
        return MEM_HIT;
    }

    s->page_faults++;

    if (algoritmo_atual == ALG_GLOBAL || quadros_de[proc] < mem_cota(proc))
        for (int i = 0; i < NUM_QUADROS && f < 0; i++)
            if (RAM_free[i])
                f = i;

    if (f >= 0) {
        ocupar(f, proc, pagina, 0);
        *e = (EntradaTP){1, f, op == OP_W, pc, 1, relogio};
        s->faults_livre++;
        if (verboso)
            printf("A%d access(m%02d,%s) PC=%d: PAGE FAULT -> quadro livre q%02d\n",
                   proc + 1, pagina, nome_op(op), pc, f);
        return MEM_FAULT_LIVRE;
    }

    f = substitute(proc);
    int vp = RAM[f].proc, vpag = RAM[f].pagina;
    EntradaTP *v = &TP[vp][vpag];
    int suja = v->modify;
    v->valid = v->modify = v->referenced = 0;
    v->frame = -1;
    liberar(f);

    ocupar(f, proc, pagina, 1);
    e->frame = f;
    sw_inserir((PedidoSwap){proc, pagina, f, op, pc, suja});
    if (suja)
        s->faults_suja++;
    else
        s->faults_limpa++;

    if (verboso)
        printf("A%d access(m%02d,%s) PC=%d: PAGE FAULT -> %s_substitute escolheu q%02d (A%d.m%02d, %s), "
               "aguarda %d IRQ3\n", proc + 1, pagina, nome_op(op), pc,
               algoritmo_atual == ALG_LOCAL ? "local" : "global", f, vp + 1, vpag,
               suja ? "suja" : "limpa", suja ? 2 : 1);
    return MEM_FAULT_SWAP;
}

int mem_irq3(void)
{
    if (sw_tamanho == 0)
        return MEM_IRQ3_PERDIDA;

    PedidoSwap p = sw_retirar();
    if (p.contador > 0) {
        p.contador--;
        sw_inserir(p);
        if (verboso)
            printf("IRQ3: pagina suja de q%02d gravada no swap; pedido A%d.m%02d volta ao fim da Sw_Queue\n",
                   p.frame, p.proc + 1, p.pagina);
        return MEM_IRQ3_REENFILEIRADO;
    }

    TP[p.proc][p.pagina] = (EntradaTP){1, p.frame, p.op == OP_W, p.pc, 1, relogio};
    RAM[p.frame].em_transito = 0;
    if (verboso)
        printf("IRQ3: A%d.m%02d carregada do swap em q%02d -> A%d desbloqueado\n",
               p.proc + 1, p.pagina, p.frame, p.proc + 1);
    return p.proc;
}

void mem_relogio(void)
{
    for (int f = 0; f < NUM_QUADROS; f++)
        if (!RAM_free[f] && !RAM[f].em_transito)
            TP[RAM[f].proc][RAM[f].pagina].referenced = 0;
}

void mem_liberar_processo(int proc)
{
    for (int f = 0; f < NUM_QUADROS; f++)
        if (!RAM_free[f] && RAM[f].proc == proc)
            liberar(f);
    for (int pag = 0; pag < NUM_PAGINAS; pag++) {
        TP[proc][pag].valid = TP[proc][pag].referenced = 0;
        TP[proc][pag].frame = -1;
    }
    ativo[proc] = 0;
}

EstatMem mem_estatisticas(int proc)
{
    return estat[proc];
}

int mem_quadros_de(int proc)
{
    return quadros_de[proc];
}

int mem_cota(int proc)
{
    int k = 0, ordem = 0;
    for (int i = 0; i < NUM_APPS; i++) {
        if (ativo[i]) {
            ordem += i < proc;
            k++;
        }
    }
    return ativo[proc] ? NUM_QUADROS / k + (ordem < NUM_QUADROS % k) : 0;
}

int mem_posicao_swap(int proc)
{
    for (int i = 0; i < sw_tamanho; i++)
        if (Sw_Queue[(sw_inicio + i) % NUM_APPS].proc == proc)
            return i + 1;
    return 0;
}

void mem_imprimir(FILE *out)
{
    fprintf(out, "Sw_Queue:");
    if (sw_tamanho == 0)
        fprintf(out, " vazia");
    for (int i = 0; i < sw_tamanho; i++) {
        PedidoSwap *p = &Sw_Queue[(sw_inicio + i) % NUM_APPS];
        fprintf(out, " [A%d.m%02d -> q%02d, faltam %d IRQ3]", p->proc + 1, p->pagina, p->frame, p->contador + 1);
    }

    fprintf(out, "\n\nRAM (M = modificada, R = referenciada, ~ = carregando do swap)\n");
    for (int f = 0; f < NUM_QUADROS; f++) {
        char c[32] = "livre";
        if (!RAM_free[f]) {
            EntradaTP *e = &TP[RAM[f].proc][RAM[f].pagina];
            if (RAM[f].em_transito)
                sprintf(c, "A%d.m%02d ~", RAM[f].proc + 1, RAM[f].pagina);
            else
                sprintf(c, "A%d.m%02d %c%c", RAM[f].proc + 1, RAM[f].pagina,
                        e->modify ? 'M' : '-', e->referenced ? 'R' : '-');
        }
        fprintf(out, "  q%02d %-10s%s", f, c, f % 4 == 3 ? "\n" : " |");
    }
    fprintf(out, "RAM_free: ");
    for (int f = 0; f < NUM_QUADROS; f++)
        fputc(RAM_free[f] ? '1' : '0', out);
    fputc('\n', out);

    const char *linhas[] = {"valid", "frame", "M", "R", "when"};
    for (int p = 0; p < NUM_APPS; p++) {
        fprintf(out, "\nTP de A%d (%d quadros", p + 1, quadros_de[p]);
        if (algoritmo_atual == ALG_LOCAL && ativo[p])
            fprintf(out, ", cota %d", mem_cota(p));
        fprintf(out, ")\n  pagina|");
        for (int pag = 0; pag < NUM_PAGINAS; pag++)
            fprintf(out, "  m%02d", pag);
        for (int l = 0; l < 5; l++) {
            fprintf(out, "\n  %-6s|", linhas[l]);
            for (int pag = 0; pag < NUM_PAGINAS; pag++) {
                EntradaTP *e = &TP[p][pag];
                char c[16] = "-";
                if (l == 0)
                    sprintf(c, "%d", e->valid);
                else if (l == 1 && e->frame >= 0)
                    sprintf(c, "%sq%02d", e->valid ? "" : "~", e->frame);
                else if (l > 1 && e->valid)
                    sprintf(c, "%d", l == 2 ? e->modify : l == 3 ? e->referenced : e->when);
                fprintf(out, "%5s", c);
            }
        }
        fputc('\n', out);
    }
}
