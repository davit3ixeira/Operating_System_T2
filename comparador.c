#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "constants.h"
#include "memoria.h"

static int inicial[NUM_APPS];
static Decisao *carga[NUM_APPS];

static void gerar_carga(int semente, int max)
{
    for (int p = 0; p < NUM_APPS; p++) {
        int mem;
        srand(semente + 100 * (p + 1));
        mem = inicial[p] = rand() % NUM_PAGINAS;
        for (int i = 0; i < max; i++) {
            sortear_iteracao(mem, &carga[p][i]);
            if (carga[p][i].acessa_mem)
                mem = carga[p][i].pagina;
        }
    }
}

static void acessar(int p, int pagina, int op, int pc)
{
    if (mem_acessar(p, pagina, op, pc) == MEM_FAULT_SWAP)
        while (mem_irq3() != p)
            ;
}

static void simular(int algoritmo, int max, EstatMem res[NUM_APPS])
{
    mem_inicializar(algoritmo, 0);
    for (int p = 0; p < NUM_APPS; p++)
        acessar(p, inicial[p], op_da_pagina(inicial[p]), 0);

    for (int i = 0; i < max; i++) {
        for (int p = 0; p < NUM_APPS; p++) {
            Decisao *d = &carga[p][i];
            if (d->acessa_mem)
                acessar(p, d->pagina, d->op_mem, i + 1);
            mem_relogio();
        }
    }
    for (int p = 0; p < NUM_APPS; p++) {
        res[p] = mem_estatisticas(p);
        mem_liberar_processo(p);
    }
}

int main(int argc, char *argv[])
{
    int max = argc > 1 ? atoi(argv[1]) : 1000;
    int sementes = argc > 2 ? atoi(argv[2]) : 10;
    EstatMem total[2], res[NUM_APPS];
    double pf_proc[2][NUM_APPS] = {{0}};

    for (int p = 0; p < NUM_APPS; p++)
        carga[p] = malloc(max * sizeof(Decisao));
    memset(total, 0, sizeof total);

    printf("Comparacao LOCAL x GLOBAL: MAX=%d, sementes %d..%d, mesma carga para os dois\n\n",
           max, SEMENTE, SEMENTE + sementes - 1);
    printf("Semente |  LOCAL: PF  livre  limpa   suja    taxa | GLOBAL: PF  livre  limpa   suja    taxa\n");

    for (int s = SEMENTE; s < SEMENTE + sementes; s++) {
        gerar_carga(s, max);
        printf(" %6d |", s);
        for (int a = 0; a < 2; a++) {
            EstatMem t;
            memset(&t, 0, sizeof t);
            simular(a == 0 ? ALG_LOCAL : ALG_GLOBAL, max, res);
            for (int p = 0; p < NUM_APPS; p++) {
                t.acessos += res[p].acessos;
                t.page_faults += res[p].page_faults;
                t.faults_livre += res[p].faults_livre;
                t.faults_limpa += res[p].faults_limpa;
                t.faults_suja += res[p].faults_suja;
                pf_proc[a][p] += res[p].page_faults;
            }
            printf("   %8d %6d %6d %6d %6.1f%% |", t.page_faults, t.faults_livre, t.faults_limpa,
                   t.faults_suja, 100.0 * t.page_faults / t.acessos);
            total[a].acessos += t.acessos;
            total[a].page_faults += t.page_faults;
            total[a].faults_livre += t.faults_livre;
            total[a].faults_limpa += t.faults_limpa;
            total[a].faults_suja += t.faults_suja;
        }
        printf("\n");
    }

    printf("  Media |");
    for (int a = 0; a < 2; a++)
        printf("   %8.1f %6.1f %6.1f %6.1f %6.1f%% |", (double)total[a].page_faults / sementes,
               (double)total[a].faults_livre / sementes, (double)total[a].faults_limpa / sementes,
               (double)total[a].faults_suja / sementes, 100.0 * total[a].page_faults / total[a].acessos);

    printf("\n\nIRQ3 necessarias (limpa + 2 x suja): LOCAL = %.1f | GLOBAL = %.1f\n",
           (double)(total[0].faults_limpa + 2 * total[0].faults_suja) / sementes,
           (double)(total[1].faults_limpa + 2 * total[1].faults_suja) / sementes);
    printf("Page faults do GLOBAL em relacao ao LOCAL: %+.1f%%\n",
           100.0 * (total[1].page_faults - total[0].page_faults) / total[0].page_faults);

    printf("\nPage faults por processo (media):    A1     A2     A3     A4     A5\n");
    for (int a = 0; a < 2; a++) {
        printf("  %-33s", a == 0 ? "LOCAL" : "GLOBAL");
        for (int p = 0; p < NUM_APPS; p++)
            printf(" %6.1f", pf_proc[a][p] / sementes);
        printf("\n");
    }
    for (int p = 0; p < NUM_APPS; p++)
        free(carga[p]);
    return 0;
}
