execute_process(COMMAND "${PLAYER}" --inspect-scene
    COMMAND_ERROR_IS_FATAL ANY OUTPUT_VARIABLE staged)
execute_process(COMMAND "${PLAYER}" --inspect-scene --scene "${SCENE}"
    COMMAND_ERROR_IS_FATAL ANY OUTPUT_VARIABLE authored)
if(NOT staged MATCHES "^id,mesh,meshRevision,texture,textureRevision," OR NOT staged STREQUAL authored)
    message(FATAL_ERROR "Default scene does not match ${SCENE}\nDefault\n${staged}\nAuthored\n${authored}")
endif()
