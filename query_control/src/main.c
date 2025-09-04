#include <hello.h>
#include <socket_utils.h>
#include <op_code.h>
#include <protocolo.h>
#include <stdlib.h>
#include <commons/config.h>
#include <commons/log.h>

int main(int argc, char* argv[]) {
    saludar("query_control");
    
    t_log* logger = iniciar_logger("Query_Control.log", "Query_Control", LOG_LEVEL_INFO);
    t_config* config = leer_config("confQuery.cfg", logger);
    if (!config) {
        log_error(logger, "No se pudo abrir el archivo de configuración");
        return EXIT_FAILURE;
    }
    
    char* ip_master = config_get_string_value(config, "IP_MASTER");
    int puerto_master = config_get_int_value(config, "PUERTO_MASTER");

    crear_conexion(ip_master, puerto_master);

    
    
    return 0;
}
