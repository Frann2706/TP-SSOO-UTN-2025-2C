#include <hello.h>
#include <socket_utils.h>
#include <op_code.h>
#include <protocolo.h>
#include <stdlib.h>
#include <commons/config.h>
#include <commons/log.h>

int main(int argc, char* argv[]) {
    // me asguro de que se indico el dispositivo
    if (argc != 4) {
        printf("Uso: %s [archivo_config] [archivo_query] [prioridad]", argv[0]);
        return EXIT_FAILURE;
    }
    
    char* path = argv[2];
    int prioridad = atoi(argv[3]);

    t_log* logger = iniciar_logger("Query_Control.log", "Query_Control", LOG_LEVEL_INFO);
    t_config* config = leer_config("confQuery.cfg", logger); // desp cambiamos confQuery.cfg por argv[1]
    if (!config) {
        log_error(logger, "No se pudo abrir el archivo de configuración");
        return EXIT_FAILURE;
    }
    
    char* ip_master = config_get_string_value(config, "IP_MASTER");
    int puerto_master = config_get_int_value(config, "PUERTO_MASTER");

    int socket_master = crear_conexion(ip_master, puerto_master);
    log_info(logger,"## Conexión al Master exitosa. IP: %s, Puerto: %d",ip_master,puerto_master);

    log_info(logger,"## Solicitud de ejecución de Query: %s, prioridad: %d",path,prioridad);
    enviar_path_y_prioridad(socket_master, path, prioridad);
    
    while (1){
        int cod_op = recibir_operacion(socket_master, logger);
        switch(cod_op){

            case FIN_QUERY: {
                log_info(logger,"## Query Finalizada - FIN DE QUERY");
                break;
            }
            
            case FIN_ERROR:{
                t_list* valores = recibir_paquete(socket_master);
                int error = *(int*) list_get(valores, 0);

                switch (error){

                    case ERROR_FUERA_DE_LIMITE:{
                        log_info(logger,"## Query Finalizada - <FUERA DE LIMITE>");
                        break;
                    }
                    
                    case ERROR_FILE_PREEXISTENTE:{
                        log_info(logger,"## Query Finalizada - <FILE PREEXISTENTE>");
                        break;
                    }

                    case ERROR_FILE_INEXISTENTE:{
                        log_info(logger,"## Query Finalizada - <FILE INEXISTENTE>");
                        break;
                    }

                    case ERROR_ESPACIO_INSUFICIENTE:{
                        log_info(logger,"## Query Finalizada - <ESPACIO INSUFICIENTE>");
                        break;
                    }

                    case ERROR_ESCRITURA_NO_PERMITIDA:{
                        log_info(logger,"## Query Finalizada - <ESCRITURA NO PERMITIDA>");
                        break;
                    }
                
                }

                list_destroy_and_destroy_elements(valores, free);
                break;
            }

            case OP_QC_RECIBE_LECTURA:{

                t_list* valores = recibir_paquete(socket_master);
                char* nombre_archivo = (char*) list_get(valores, 0);
                char* nombre_tag     = (char*) list_get(valores, 1);
                char* MENSAJE        = (char*) list_get(valores, 2);

                log_info(logger,"Me llego examentamente %s y renovaron a borjita",MENSAJE);
                // log_info(logger,"## Lectura realizada: Archivo <%s:%s>, contenido: <%s>", nombre_archivo, nombre_tag, MENSAJE);

                list_destroy_and_destroy_elements(valores, free);
                break;
            }

            case -1:{
                log_error(logger, "Se desconectó el Kernel");
                config_destroy(config);
                log_destroy(logger);
                liberar_conexion(socket_master);
                return EXIT_FAILURE;
            }
            case 1: {
                log_warning(logger, "Operacion desconocida en QC");
                break;
            }
        }
        
    }
    config_destroy(config);
    log_destroy(logger);
    liberar_conexion(socket_master);
    
    return 0;
}
