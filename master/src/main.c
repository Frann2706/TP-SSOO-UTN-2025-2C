#include <hello.h>
#include <socket_utils.h>
#include <op_code.h>
#include <protocolo.h>
#include <stdlib.h>
#include <commons/config.h>
#include <commons/log.h>

int main(int argc, char* argv[]) {
    saludar("master");
    
    t_log* logger = iniciar_logger("Master.log", "MASTER", LOG_LEVEL_INFO);
    t_config* config = leer_config("confMaster.cfg", logger);
    if (!config) {
        log_error(logger, "No se pudo abrir el archivo de configuración");
        return EXIT_FAILURE;
    }

    return 0;

}
