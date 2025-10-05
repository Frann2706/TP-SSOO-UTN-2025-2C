#ifndef EXTERNPLANI_H
#define EXTERNPLANI_H

//Planificador
void iniciar_planificador();

//Prioridades
void intentar_despachar_prioridades(t_log* logger);
void solicitar_desalojo(int worker_sock);
void* hilo_aging(void* _);
void ordenar_ready(void);


#endif