cmake_minimum_required(VERSION 3.24)
find_package(Git REQUIRED)
get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
execute_process(COMMAND "${GIT_EXECUTABLE}" submodule update --init --recursive WORKING_DIRECTORY "${root}" COMMAND_ERROR_IS_FATAL ANY)
