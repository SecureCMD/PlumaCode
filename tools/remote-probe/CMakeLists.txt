# remote-probe (phase 7): connects with ssh as PlumaCode will, installs plumacode-agent and
# measures what opening a remote folder costs.
qt_add_executable(remote-probe main.cpp)
target_link_libraries(remote-probe PRIVATE Qt6::Widgets plumashared)
target_compile_definitions(remote-probe PRIVATE PLUMACODE_AGENT_VERSION="${PROJECT_VERSION}")
set_target_properties(remote-probe PROPERTIES MACOSX_BUNDLE FALSE WIN32_EXECUTABLE FALSE)
