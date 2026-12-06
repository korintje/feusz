# feusz._core and the feusz package (plan D4 ②; a Phase B prototype of the
# wheel, built with scikit-build-core as plan §5 says)
nanobind_add_module(feusz_pymodule NB_STATIC module.cpp)
set_target_properties(feusz_pymodule PROPERTIES
    OUTPUT_NAME _core
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/python/feusz"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/python/feusz")
foreach(config ${CMAKE_CONFIGURATION_TYPES})
    string(TOUPPER ${config} c)
    set_target_properties(feusz_pymodule PROPERTIES
        LIBRARY_OUTPUT_DIRECTORY_${c} "${CMAKE_BINARY_DIR}/python/feusz"
        RUNTIME_OUTPUT_DIRECTORY_${c} "${CMAKE_BINARY_DIR}/python/feusz")
endforeach()
target_link_libraries(feusz_pymodule PRIVATE Feusz::render Feusz::python Qt6::Gui)
feusz_set_warnings(feusz_pymodule)

# the package beside it; in a development build, where Qt's DLLs are
configure_file(feusz/__init__.py "${CMAKE_BINARY_DIR}/python/feusz/__init__.py" COPYONLY)
if(WIN32)
    get_target_property(_qtcore Qt6::Core IMPORTED_LOCATION_RELEASE)
    if(NOT _qtcore)
        get_target_property(_qtcore Qt6::Core IMPORTED_LOCATION)
    endif()
    get_filename_component(_qtbin "${_qtcore}" DIRECTORY)
    file(WRITE "${CMAKE_BINARY_DIR}/python/feusz/_paths.py"
        "# Written by CMake for this build: where its DLLs are\n"
        "dll_dirs = [r\"${_qtbin}\", r\"${CMAKE_BINARY_DIR}\"]\n")
endif()

# (the wheel takes this component only, not the application)
if(SKBUILD)
    install(TARGETS feusz_pymodule
        LIBRARY DESTINATION feusz COMPONENT python
        RUNTIME DESTINATION feusz COMPONENT python)
    install(FILES feusz/__init__.py DESTINATION feusz COMPONENT python)
endif()
