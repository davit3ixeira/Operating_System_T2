#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "constants.h"

int main(int argc, char *argv[])
{
    if (argc < 3)
        return 1;
    int fd = atoi(argv[1]), tick = atoi(argv[2]);
    Msg m;

    srand(SEMENTE);
    while (1) {
        usleep(tick * 1000);
        memset(&m, 0, sizeof m);
        m.tipo = MSG_IRQ;
        m.irq[0] = 1;
        m.irq[1] = rand() % 100 < P_IRQ1;
        m.irq[2] = rand() % 100 < P_IRQ2;
        m.irq[3] = rand() % 100 < P_IRQ3;
        if (write(fd, &m, sizeof m) < 0)
            return 0;
    }
}
