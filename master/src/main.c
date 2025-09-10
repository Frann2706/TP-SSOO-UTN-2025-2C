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

int main(int argc, char* argv[]) {
    saludar("master");
    
    t_log* logger = iniciar_logger("Master.log", "MASTER", LOG_LEVEL_INFO);
    t_config* config = leer_config("confMaster.cfg", logger);
    if (!config) {
        log_error(logger, "No se pudo abrir el archivo de configuración");
        return EXIT_FAILURE;
    }

    int puerto = config_get_int_value(config, "PUERTO_ESCUCHA");
    char* algoritmo = config_get_string_value(config, "ALGORITMO_PLANIFICACION");
    int tiempo = config_get_int_value(config, "TIEMPO_AGING");

    g_workers  = list_create();
    g_qc_by_sock = list_create();
    g_ready_fifo = queue_create();
    
    iniciar_servidores(puerto, logger);

    return 0;
}

// para recibir el path y la prioridad
//t_list* lst = recibir_paquete(sock); // op == OP_PATH_PRIORIDAD
//char* path_rx = list_get(lst, 0); // (usalo directo)
//int*  prio_rx = list_get(lst, 1);
//int prio = *prio_rx;
//free(prio_rx);
//list_destroy(lst2);
//cuando terminas de usar path_rx , free(path_rx)