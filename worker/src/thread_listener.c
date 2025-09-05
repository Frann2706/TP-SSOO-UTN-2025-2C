#include "thread_listener.h"
#include <op_code.h>
#include <commons/log.h>
#include <stdlib.h>
#include <protocolo.h>
#include <worker.h>

extern int socket_storage;
extern int socket_master;
extern int block_size;
extern t_log* logger;
extern bool laburo;

void* master_escuchar(void* args){
    
    while (1){
    
        int cod_op = recibir_operacion(socket_master, logger);

        switch (cod_op){

            case EJECUTAR_CONTEXTO:{
                log_info(logger, "A laburar papi");

                laburo = true;
                break;
            }

            case DESALOJO:{

                log_info(logger, "desalojandin ando");

                break;
            }

            case DESALOJO_EXIT:{

                log_info(logger, "desalojandin finiquitandin");

                break;
            }

            default:{
                break;
            }
        }
    }
}

