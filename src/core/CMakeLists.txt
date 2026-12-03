add_library(feusz_core STATIC
    error.h
    spec.h spec.cpp
    pyrepr.h pyrepr.cpp
    setting.h setting.cpp
    widget.h widget.cpp
    document.h document.cpp
    operations.h operations.cpp
    commandinterface.h commandinterface.cpp
    vszreader.h vszreader.cpp
    vszwriter.h vszwriter.cpp
    dataset.h dataset.cpp
    dates.h dates.cpp
    simpleread.h simpleread.cpp
    linkedfile.h linkedfile.cpp
    importplugins.h importplugins.cpp
    readfits.h readfits.cpp
    readcsv.h readcsv.cpp
    derived.h derived.cpp
    expression.h expression.cpp
    customs.h
)
add_library(Feusz::core ALIAS feusz_core)

# The Veusz compatibility contract, extracted from the reference
# implementation by tools/spec_extract (see docs/plan, principle 1).
qt_add_resources(feusz_core "feusz_spec"
    PREFIX "/feusz/spec"
    BASE "${PROJECT_SOURCE_DIR}/spec"
    FILES "${PROJECT_SOURCE_DIR}/spec/veusz-4.2.1.json"
)

target_include_directories(feusz_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(feusz_core PUBLIC Qt6::Core)
feusz_set_warnings(feusz_core)
