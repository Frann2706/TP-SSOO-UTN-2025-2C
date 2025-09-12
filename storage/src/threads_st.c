#include "threads_st.h"
#include <storage.h>
#include <socket_utils.h>
#include <commons/log.h>
#include <stdlib.h>
#include <string.h>
#include <protocolo.h>

//acepta conexiones, inicia un hilo por cliente
extern t_log* logger;

void iniciar_servidor_storage(t_log* logger, int puerto) {
    int socket_servidor = iniciar_servidor(puerto, logger);
    log_info(logger, "Servidor de Memoria escuchando en el puerto %d", puerto);

    while (1) {
        int socket_cliente = esperar_cliente(socket_servidor, logger);

        if (socket_cliente == -1) {
            log_error(logger, "Error aceptando cliente");
            continue;
        }

        t_args_server* args = malloc(sizeof(t_args_server));
        args->socket_cliente = socket_cliente;
        args->logger = logger;

        pthread_t hilo_cliente;
        pthread_create(&hilo_cliente, NULL, atender_cliente, (void*)args);
        pthread_detach(hilo_cliente); 
    }
}

void* atender_cliente(void* args) {
    t_args_server* datos = (t_args_server*) args;
    int socket_cliente = datos->socket_cliente;
    t_log* logger = datos->logger;
    free(datos);

    while (1) {
        
        int cod_op = recibir_operacion(socket_cliente, logger);

        switch (cod_op) {
            
            case OP_CREATE:      
            case OP_TRUNCATE:    
            case OP_TAG:         
            case OP_COMMIT:      
            case OP_READ_BLOCK:  
            case OP_WRITE_BLOCK: 
            case OP_DELETE:
            case HANDSHAKE_STORAGE: 
            
            default:{
                log_warning(logger, "Código no manejado: %d", cod_op);
                break;
            }
            
        }

    }
    return NULL;
}