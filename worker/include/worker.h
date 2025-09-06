#ifndef WORKER_H
#define WORKER_H

#include <commons/log.h>

typedef struct {
    int qid;
    char* path_query;
    int pc;
} t_query;

void handshake_worker_storage(t_log* logger);
void handshake_worker_master(t_log* logger, char* identificador);

t_query recibir_query(socket_master);



#endif

