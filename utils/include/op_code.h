#ifndef OP_CODE_H
#define OP_CODE_H

typedef enum {
    
    HANDSHAKE_MASTER,
    HANDSHAKE_STORAGE,
    HANDSHAKE_WORKER,

    //ya lo podemos borrar jajaja
    EJECUTAR_CONTEXTO, //NOOOO OTRA VEZ NOOOOO
    EJECUTAR_QUERY,
    DESALOJO_EXIT,
    DESALOJO,


    OP_PATH_PRIORIDAD,
    MENSAJE,
    LECTURA_QUERY,
    FIN_QUERY    

} op_code;

#endif
