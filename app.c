#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include "constants.h"

static int fd_msg, fd_resp;
static Registradores *r;

static void chamar_kernel(int tipo, int dev, int op, int mem)
{
    Msg m;
    int resposta;
    memset(&m, 0, sizeof m);
    m.tipo = tipo;
    m.origem = ID;
    m.dev = dev;
    m.op = op;
    m.mem = mem;
    m.pc = r->pc;
    if (write(fd_msg, &m, sizeof m) < 0)
        exit(1);
    if (tipo != MSG_FIM && read(fd_resp, &resposta, sizeof resposta) <= 0)
        exit(1);
}

int main(int argc, char *argv[])
{
    Decisao d;

    if (argc < 6) {
        printf("este programa e iniciado pelo kernelSim\n");
        return 1;
    }
    fd_msg = atoi(argv[1]);
    fd_resp = atoi(argv[2]);
    r = (Registradores *)shmat(atoi(argv[3]), 0, 0) + (ID - 1);
    int max = atoi(argv[4]), tick = atoi(argv[5]);

    srand(SEMENTE + 100 * ID);
    r->mem = rand() % NUM_PAGINAS;
    chamar_kernel(MSG_ACCESS, 0, op_da_pagina(r->mem), r->mem);

    while (r->pc < max) {
        r->pc++;
        usleep(tick * 1000);
        sortear_iteracao(r->mem, &d);
        if (d.acessa_mem) {
            r->mem = d.pagina;
            chamar_kernel(MSG_ACCESS, 0, d.op_mem, d.pagina);
        }
        if (d.faz_syscall)
            chamar_kernel(MSG_SYSCALL, d.dev, d.op_dev, r->mem);
        usleep(tick * 1000);
    }
    chamar_kernel(MSG_FIM, 0, 0, r->mem);
    return 0;
}
