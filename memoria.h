#ifndef MEMORIA_H
#define MEMORIA_H

#include <stdio.h>
#include "constants.h"

#define ALG_LOCAL 0
#define ALG_GLOBAL 1

#define MEM_HIT 0
#define MEM_FAULT_LIVRE 1
#define MEM_FAULT_SWAP 2

#define MEM_IRQ3_PERDIDA -1
#define MEM_IRQ3_REENFILEIRADO -2

typedef struct {
    int valid, frame, modify, when, referenced;
    long instante;
} EntradaTP;

typedef struct {
    int acessos, hits, page_faults, faults_livre, faults_limpa, faults_suja;
} EstatMem;

void mem_inicializar(int algoritmo, int verboso);
const char *mem_nome_algoritmo(void);
int mem_acessar(int proc, int pagina, int op, int pc);
int mem_irq3(void);
void mem_relogio(void);
void mem_liberar_processo(int proc);
int local_substitute(int proc);
int global_substitute(int proc);

EstatMem mem_estatisticas(int proc);
int mem_quadros_de(int proc);
int mem_cota(int proc);
int mem_posicao_swap(int proc);
void mem_imprimir(FILE *out);

#endif
