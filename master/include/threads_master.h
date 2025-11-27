#ifndef THREADS_MASTER_H
#define THREADS_MASTER_H

#include <commons/log.h>

typedef struct {
    int   sock;
    char* id;      // recibido en HANDSHAKE_MASTER
    int current_qid;  // id del query actual, si esta desocupado -1
    bool  siendo_desalojado;
} t_worker;

typedef struct {
    int   qc_sock;
    char* path;
    int   prioridad;
    int   query_id;   // autoincremental para logging
    int pc;
    bool  finalizar_ejecucion;
} t_qc_query;

typedef struct {
    int   socket_cliente;
    t_log* logger;
} t_args_cliente;




/* (Opcional, si más adelante los sacás de threads_master.c)
extern sem_t sem_worker_libre;
extern sem_t sem_query_ready;
*/

/* Arranca el servidor del Master y crea un hilo por cliente. */
void iniciar_servidores(int puerto, t_log* logger);

/* Handler por cliente (Worker o Query Control). */
void* atender_cliente(void* arg);



#endif
