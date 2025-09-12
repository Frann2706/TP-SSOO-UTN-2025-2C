#include <hello.h>
#include <socket_utils.h>
#include <op_code.h>
#include <protocolo.h>
#include <stdlib.h>
#include <commons/collections/queue.h>
#include <commons/collections/dictionary.h>
#include <commons/config.h>
#include <commons/log.h>

t_list* g_workers  = NULL;
t_dictionary* g_qc_by_sock = NULL;
t_dictionary* g_exec_by_worker = NULL;
t_queue* g_ready_fifo;

t_log* logger;

int main(int argc, char* argv[]) {
    saludar("master");
    
    logger = iniciar_logger("Master.log", "MASTER", LOG_LEVEL_INFO);
    t_config* config = leer_config("confMaster.cfg", logger);
    if (!config) {
        log_error(logger, "No se pudo abrir el archivo de configuración");
        return EXIT_FAILURE;
    }

    int puerto = config_get_int_value(config, "PUERTO_ESCUCHA");
    char* algoritmo = config_get_string_value(config, "ALGORITMO_PLANIFICACION");
    int tiempo = config_get_int_value(config, "TIEMPO_AGING");

    g_workers  = list_create();
    g_qc_by_sock = dictionary_create();
    g_exec_by_worker = dictionary_create();
   
    iniciar_planificador(logger);
    iniciar_servidores(puerto, logger);

    return 0;
}
