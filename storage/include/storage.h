#ifndef STORAGE_H
#define STORAGE_H

#include <commons/log.h>
#include <commons/config.h>
#include <socket_utils.h>

static int mkdir_si_no_existe(const char* dir);

bool montar_o_formatear_fs(void);


#endif