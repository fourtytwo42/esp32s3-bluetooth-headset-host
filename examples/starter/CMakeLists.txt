cmake_minimum_required(VERSION 3.22)
# Here the component is next door. A copy of this folder elsewhere downloads it: see main/idf_component.yml.
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/../../components/br_headset")
    set(EXTRA_COMPONENT_DIRS "../../components")
endif()
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
project(headset_starter)
