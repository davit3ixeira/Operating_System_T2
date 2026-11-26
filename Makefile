CC = gcc
CFLAGS = -Wall -Wextra -std=gnu11 -g
APPS = a1 a2 a3 a4 a5

all: kernelSim interControllerSim $(APPS) comparador

kernelSim: kernelSim.c memoria.c memoria.h constants.h
	$(CC) $(CFLAGS) -o $@ kernelSim.c memoria.c

interControllerSim: interControllerSim.c constants.h
	$(CC) $(CFLAGS) -o $@ interControllerSim.c

$(APPS): a%: app.c constants.h
	$(CC) $(CFLAGS) -DID=$* -o $@ app.c

comparador: comparador.c memoria.c memoria.h constants.h
	$(CC) $(CFLAGS) -o $@ comparador.c memoria.c

run: all
	./kernelSim global

demo: all
	./kernelSim global 200 100

comparar: comparador
	./comparador 1000 10

clean:
	rm -f kernelSim interControllerSim $(APPS) comparador

.PHONY: all run demo comparar clean
