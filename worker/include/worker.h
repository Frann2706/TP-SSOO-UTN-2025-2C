#ifndef WORKER_H
#define WORKER_H

#include <commons/log.h>

typedef struct {
    int qid;
    char* path_query;
    int pc;
} t_query;

typedef struct worker{
    int qid;
    char* path;
    t_list* instrucciones;
} t_query_data;


void handshake_worker_storage(t_log* logger);
void handshake_worker_master(t_log* logger, char* identificador);

t_query recibir_query(int socket_master);

t_list* cargar_instrucciones(char* path_script, t_log* logger);

void free_query_data(t_query_data* query);

t_query_data* query_data_cargar_o_guardar(int qid, char* path_script, t_log* logger);

int ejecutar_instruccion(char* linea, t_log* logger);

#endif

