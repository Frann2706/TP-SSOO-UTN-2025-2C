#include "threads_master.h"
#include <socket_utils.h>
#include <stdlib.h>
#include <op_code.h>
#include <protocolo.h>
#include <string.h>
#include <pthread.h>
#include <protocolo.h>
#include <commons/log.h>

void iniciar_servidores(int puerto, t_log* logger){
    int socket_servidor = iniciar_servidor(puerto, logger);


    while (1){
        int socket_cliente = esperar_cliente(socket_servidor, logger);

        if (socket_cliente == -1){
            log_error(logger, "Errorsini nardiellini");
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

void* atender_cliente(void* args){
    t_args_server* datos = (t_args_server*) args;
    int socket_cliente = datos->socket_cliente;
    t_log* logger = datos->logger;
    free(datos);

    while (1){
        
        int cod_op = recibir_operacion(socket_cliente, logger);

        switch (cod_op){
            case OP_PATH_PRIORIDAD:{
                log_info(logger, "SE CONECTO EL QUERY_MASTER");

                //ejecutar_handshake_query_control(parametros) , 
                // hace un nuevo archivo corte memoria con operaciones_m 
                // y ahi pone eso y adentro t_lit* srt = recibir_paquete(cliente, logger); 
                // y dsps char* path = list_get(srt, 0);
                // int* priori = list_get(srt, 1);
                // int prioridad = *priori;
                // free(priori);
                // list_and_destroy(srt);
                
                break;
            }
            
            case -1:{
                log_info(logger, "se desconecto un cliente");
                break;
            }

            default:{
                break;
            }
        }

    }

}