#include <hello.h>
#include <socket_utils.h>
#include <op_code.h>
#include <protocolo.h>
#include <stdlib.h>
#include <commons/collections/queue.h>
#include <commons/collections/dictionary.h>
#include <commons/config.h>
#include <commons/log.h>
#include <threads_master.h>
#include <Planificadores.h>
#include <externplani.h>
#include <externthreads.h>


t_list* g_workers  = NULL;
t_dictionary* g_qc_by_sock = NULL;
t_dictionary* g_exec_by_worker = NULL;
t_queue* g_ready_fifo;

t_log* logger;
char* algoritmo;
int tiempo;

int main(int argc, char* argv[]) {
    /*
    // Buenas gente leyendo esto, esto es para dsps en el futuro tengamos lo de la config y bla bla bla, bueno, ya lo tenemos hecho (estoy aburrido y no quiero codear solo)
    if (argc != 2) {
        printf("Uso: %s [archivo_config]", argv[0]);
        return EXIT_FAILURE;
    }

    char* config_path = argv[1];
    char* DEFAULT_CONFIG_DIR  = "./configsMASTER/";
    char ruta_completa[256];
    snprintf(ruta_completa, sizeof(ruta_completa), "%s%s", DEFAULT_CONFIG_DIR, config_path);
    */

    logger = iniciar_logger("Master.log", "MASTER", LOG_LEVEL_INFO);
    t_config* config = leer_config("confMaster.cfg", logger);
    if (!config) {
        log_error(logger, "No se pudo abrir el archivo de configuración");
        return EXIT_FAILURE;
    }

    int puerto = config_get_int_value(config, "PUERTO_ESCUCHA");
    algoritmo = config_get_string_value(config, "ALGORITMO_PLANIFICACION");
    tiempo = config_get_int_value(config, "TIEMPO_AGING");

    g_workers  = list_create();
    g_qc_by_sock = dictionary_create();
    g_exec_by_worker = dictionary_create();
       
    iniciar_planificador();
    iniciar_servidores(puerto, logger);

    return 0;
}



