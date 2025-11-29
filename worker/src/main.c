#include <hello.h>
#include <socket_utils.h>
#include <op_code.h>
#include <protocolo.h>
#include <stdlib.h>
#include <commons/config.h>
#include <commons/log.h>
#include <commons/collections/dictionary.h>
#include <commons/collections/list.h>
#include <worker.h>
#include <thread_listener.h>
#include <thread_interpreter.h>
#include <memoria.h>
#include <pthread.h>
#include <stdio.h>
#include <semaphore.h>
#include <time.h>
#include <unistd.h>

int socket_storage;
int socket_master;
t_log* logger;

char* ip_master;
int puerto_master;

char* ip_storage;
int puerto_storage;
char* algoritmo;

int block_size;
int tam_memoria;
int retardo_memoria;

char* path_queries;

t_list* lista_query_data = NULL;

sem_t sem_execute;

void leer_configuracion(t_config* config);
void cargar_estructuras();

int main(int argc, char* argv[]) {
    if (argc != 3) {
        printf("Uso: %s [archivo_config] [ID Worker]", argv[0]);
        return EXIT_FAILURE;
    }

    char* config_path = argv[1];
    char* id = argv[2];

    char log_filename[256];
    sprintf(log_filename, "worker_%s.log", id);
    logger = iniciar_logger(log_filename, "WORKER", LOG_LEVEL_INFO);

    char* DEFAULT_CONFIG_DIR  = "./configsWORKER/ConfigWorker";
    char ruta_completa[256];
    snprintf(ruta_completa, sizeof(ruta_completa), "%s%s.cfg", DEFAULT_CONFIG_DIR, config_path);
    

    t_config* config = leer_config(ruta_completa, logger);
    if (!config) {
        log_error(logger, "No se pudo abrir el archivo de configuración");
        return EXIT_FAILURE;
    }

    leer_configuracion(config);
    cargar_estructuras();

    log_info(logger, "# Worker - Algoritmo de reemplazo elegido: %s", algoritmo);

    socket_storage = crear_conexion(ip_storage, puerto_storage);
    socket_master = crear_conexion(ip_master, puerto_master);

    //aca envio nada y me devuelve el storage
    handshake_worker_storage(logger, id);

    //aca envio el id al master
    handshake_worker_master(logger, id);

    inicializar_memoria(tam_memoria, block_size, logger);

    pthread_t tid_master, tid_interpreter;
    pthread_create(&tid_master, NULL, master_escuchar, NULL);
    pthread_create(&tid_interpreter, NULL, thread_interpreter, NULL);

    pthread_join(tid_master, NULL);
    pthread_join(tid_interpreter, NULL);

    liberar_memoria();
    config_destroy(config);
    log_destroy(logger);
    return 0;
}


void leer_configuracion(t_config* config){
    ip_master = config_get_string_value(config, "IP_MASTER");
    puerto_master = config_get_int_value(config, "PUERTO_MASTER");
    ip_storage = config_get_string_value(config, "IP_STORAGE");
    puerto_storage = config_get_int_value(config, "PUERTO_STORAGE");
    tam_memoria = config_get_int_value(config, "TAM_MEMORIA");
    retardo_memoria = config_get_int_value(config, "RETARDO_MEMORIA");
    algoritmo = config_get_string_value(config, "ALGORITMO_REEMPLAZO");
    path_queries = config_get_string_value(config, "PATH_QUERIES");
}

void cargar_estructuras(){
    lista_query_data = list_create();


    sem_init(&sem_execute, 0, 0);
}