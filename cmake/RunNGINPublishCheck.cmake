file(MAKE_DIRECTORY "${WORK_DIR}/project" "${WORK_DIR}/assets/config")
file(WRITE "${WORK_DIR}/Smoke.ngin" "<Workspace Name=\"Smoke\"><Discover><Projects Include=\"project/App.nginproj\" /></Discover></Workspace>")
file(WRITE "${WORK_DIR}/project/App.nginproj" [=[
<Executable Name="App" Version="1.0.0">
  <Build><Source Include="main.cpp" /></Build>
  <Stage><Directory From="../assets" To="content" /></Stage>
  <Publish><Archive Name="portable" Format="zip" Output="dist/App.zip" /></Publish>
</Executable>
]=])
file(WRITE "${WORK_DIR}/project/main.cpp" "int main() { return 0; }\n")
file(WRITE "${WORK_DIR}/assets/config/app.cfg" "value=42\n")
file(REMOVE "${WORK_DIR}/dist/App.zip" "${WORK_DIR}/extracted/App/content/config/app.cfg"
  "${WORK_DIR}/extracted/App/share/cps/App.cps" "${WORK_DIR}/extracted/App/bin/App${EXE_SUFFIX}")
execute_process(COMMAND "${CLI}" publish portable --project project/App.nginproj --output build
  WORKING_DIRECTORY "${WORK_DIR}" COMMAND_ERROR_IS_FATAL ANY)
file(ARCHIVE_EXTRACT INPUT "${WORK_DIR}/dist/App.zip" DESTINATION "${WORK_DIR}/extracted")
file(READ "${WORK_DIR}/extracted/App/content/config/app.cfg" config)
if(NOT config STREQUAL "value=42\n" OR NOT EXISTS "${WORK_DIR}/extracted/App/share/cps/App.cps")
  message(FATAL_ERROR "Published archive is missing its staged configuration or CPS metadata")
endif()
execute_process(COMMAND "${WORK_DIR}/extracted/App/bin/App${EXE_SUFFIX}" COMMAND_ERROR_IS_FATAL ANY)
