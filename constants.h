#ifndef CONSTANTS_H
#define CONSTANTS_H

#include <stdlib.h>

#define NUM_APPS 5
#define NUM_PAGINAS 16
#define NUM_QUADROS 32

#define MAX_PADRAO 5000
#define TICK_MS_PADRAO 500
#define SEMENTE 2026

#define P_IRQ1 10
#define P_IRQ2 5
#define P_IRQ3 50
#define P_ACESSO_MEM 30

#define OP_R 0
#define OP_W 1
#define OP_X 2

#define DEV_NENHUM -1
#define DEV_D1 0
#define DEV_D2 1
#define DEV_SWAP 2

#define MSG_IRQ 0
#define MSG_SYSCALL 1
#define MSG_ACCESS 2
#define MSG_FIM 3

#define PRONTO 0
#define EXECUTANDO 1
#define BLOQUEADO 2
#define TERMINADO 3

typedef struct {
    int tipo, irq[4], origem, dev, op, mem, pc;
} Msg;

typedef struct {
    volatile int pc, mem;
} Registradores;

typedef struct {
    int acessa_mem, pagina, op_mem, faz_syscall, dev, op_dev;
} Decisao;

static inline const char *nome_op(int op)
{
    return op == OP_R ? "R" : op == OP_W ? "W" : "X";
}

static inline const char *nome_dev(int dev)
{
    return dev == DEV_D1 ? "D1" : dev == DEV_D2 ? "D2" : "SWAP";
}

static inline int op_da_pagina(int pagina)
{
    return (pagina % 2) ? OP_R : OP_W;
}

static inline void sortear_iteracao(int mem_atual, Decisao *d)
{
    d->acessa_mem = d->faz_syscall = 0;
    if (rand() % 100 < P_ACESSO_MEM) {
        do {
            d->pagina = rand() % NUM_PAGINAS;
        } while (d->pagina == mem_atual);
        d->acessa_mem = 1;
        d->op_mem = op_da_pagina(d->pagina);
    }
    int dd = rand() % 100 + 1;
    if (dd < 15) {
        d->faz_syscall = 1;
        d->dev = (dd % 2) ? DEV_D1 : DEV_D2;
        d->op_dev = dd % 3 == 1 ? OP_R : dd % 3 == 2 ? OP_W : OP_X;
    }
}

#endif
