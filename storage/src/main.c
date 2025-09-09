#include <hello.h>
#include <socket_utils.h>
#include <op_code.h>
#include <protocolo.h>
#include <stdlib.h>
#include <commons/config.h>
#include <commons/log.h>

bool fresh_start;
int retardo_operacion;
int retardo_aceso_bloque;
char* punto_montaje;

int main(int argc, char* argv[]) {
    saludar("storage");

    t_log* logger = iniciar_logger("Storage.log", "STORAGE", LOG_LEVEL_INFO);
    t_config* config = leer_config("confStorage.cfg", logger);
    if (!config) {
        log_error(logger, "No se pudo abrir el archivo de configuración");
        return EXIT_FAILURE;
    }

    char* puerto_escucha = config_get_string_value(config, "PUERTO_ESCUCHA");

    char* start = config_get_string_value(config, "FRESH_START");
    if(strcmp(start, "TRUE") == 0){
        fresh_start = true;
    } else {
        fresh_start = false;
    }
    
    punto_montaje = config_get_string_value(config, "PUNTO_MONTAJE");
    retardo_operacion = config_get_int_value(config, "RETARDO_OPERACION");
    retardo_aceso_bloque = config_get_int_value(config, "RETARDO_ACCESO_BLOQUE");
    
    // ya leemos todo lo del archivo comun, falta lo del archivo superconfig y hashfile 

    return 0;
}
