#ifndef OP_CODE_H
#define OP_CODE_H

typedef enum {
    
    // GLOBALES
    HANDSHAKE_MASTER,
    HANDSHAKE_STORAGE,
    HANDSHAKE_WORKER,
    WTF_ERROR, // este hay q borrarlo :(

    // MASTER -> WORKER
    EJECUTAR_QUERY, // EJECUTAR QUERY + datos query
    DESALOJO_EXIT, // (Temp) EN CASO DE DESCONEXION DE QUERY, DESALOJO_EXIT + datos
    DESALOJO, // DESALOJO + qid


    // QUERY_CONTROL -> MASTER
    OP_PATH_PRIORIDAD, // Path + Prioridad del query control
    MENSAJE, // Ni idea
    LECTURA_QUERY, // Lectura recibida de Master, ni idea que datos tiene
    FIN_QUERY, // FIN Query
    FIN_ERROR,

    // MASTER -> QUERY_CONTROL

    OP_QC_RECIBE_LECTURA,
    

    // WORKER -> MASTER
    DESALOJO_RESPUESTA_OK, // Desalojo completa, se devuelve qid + pc (actualizar lista general)
    OP_WORKER_FIN_QUERY, // Lectura completada, FIN query, se devuelve qid + pc
    OP_WORKER_LECTURA, // Lectura estilo READ, se devuelve qid + ni idea que cosa

    // STORAGE 
    OP_CREATE,
    OP_TRUNCATE,
    OP_TAG,
    OP_COMMIT,
    OP_READ_BLOCK,
    OP_WRITE_BLOCK,
    OP_DELETE,

    // MEMORIA
    OP_READ,
    OP_PEDIR_PAGINA,
    OP_WRITE_PAGINA,

    // ok
    LISTO_OK,

    // errores en storage

    ERROR_FILE_INEXISTENTE,
    ERROR_FILE_PREEXISTENTE,
    ERROR_ESCRITURA_NO_PERMITIDA,
    ERROR_FUERA_DE_LIMITE,
    ERROR_ESPACIO_INSUFICIENTE,

    
} op_code;

#endif
