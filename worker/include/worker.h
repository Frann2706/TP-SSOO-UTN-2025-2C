#ifndef WORKER_H
#define WORKER_H

#include <commons/log.h>

void handshake_worker_storage(t_log* logger);

void handshake_worker_master(t_log* logger, char* identificador);

#endif

