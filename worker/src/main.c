#include <hello.h>
#include <socket_utils.h>
#include <op_code.h>
#include <protocolo.h>
#include <stdlib.h>
#include <commons/config.h>
#include <commons/log.h>

int main(int argc, char* argv[]) {
    saludar("worker");

    t_log* logger = iniciar_logger("Worker.log", "WORKER", LOG_LEVEL_INFO);
    t_config* config = leer_config("confWorker.cfg", logger);
    if (!config) {
        log_error(logger, "No se pudo abrir el archivo de configuración");
        return EXIT_FAILURE;
    }

    char* ip_master = config_get_string_value(config, "IP_MASTER");
    int puerto_master = config_get_int_value(config, "PUERTO_MASTER");
    char* ip_storage = config_get_string_value(config, "IP_STORAGE");
    int puerto_storage = config_get_int_value(config, "PUERTO_STORAGE");
    int tam_memoria = config_get_int_value(config, "TAM_MEMORIA");
    int retardo_memoria = config_get_int_value(config, "RETARDO_MEMORIA");
    char* algoritmo = config_get_string_value(config, "ALGORITMO_REEMPLAZO");
    char* path_queries = config_get_string_value(config, "PATH_QUERIES");

    


    return 0;
}
