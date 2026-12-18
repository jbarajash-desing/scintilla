#ifndef SHOW_H
#define SHOW_H

#include <stdbool.h>

// MODE_SHOW: espera el boton, ejecuta el guion de show.c, y vuelve a esperar el boton.
// No retorna. 'boton' es joint_switch_rising_edge de main.c.
void show_run(bool (*boton)(void));

#endif
