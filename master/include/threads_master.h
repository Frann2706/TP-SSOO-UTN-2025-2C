#ifndef threads_master
#define threads_master

#include <commons/log.h>

typedef struct {
    int socket_cliente;
    t_log* logger;
} t_args_server;

void iniciar_servidores(int puerto, t_log* logger);
void* atender_cliente(void* args);


#endif