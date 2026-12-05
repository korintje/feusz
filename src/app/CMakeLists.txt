# GUI components as a library so tests can drive them offscreen.
add_library(feusz_gui STATIC
    mainwindow.h mainwindow.cpp
    widgettreemodel.h widgettreemodel.cpp
    propertyeditor.h propertyeditor.cpp
    pageview.h pageview.cpp
    databrowser.h databrowser.cpp
    datacreatedialog.h datacreatedialog.cpp
    datacreate2ddialog.h datacreate2ddialog.cpp
    histodatadialog.h histodatadialog.cpp
    filterdialog.h filterdialog.cpp
    plugindialog.h plugindialog.cpp
    reloaddialog.h reloaddialog.cpp
    capturedialog.h capturedialog.cpp
    customdialog.h customdialog.cpp
    exportdialog.h exportdialog.cpp
    stylesheetdialog.h stylesheetdialog.cpp
    fullscreenview.h fullscreenview.cpp
    preferencesdialog.h preferencesdialog.cpp
    dataeditdialog.h dataeditdialog.cpp
    importdialog.h importdialog.cpp
    importtreemodel.h importtreemodel.cpp
    settingicons.h settingicons.cpp
    icons.h icons.cpp
)
add_library(Feusz::gui ALIAS feusz_gui)
target_include_directories(feusz_gui PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(feusz_gui PUBLIC Feusz::core Feusz::render Qt6::Gui Qt6::Network Qt6::Widgets
                                        Qt6::PrintSupport Qt6::Svg)
feusz_set_warnings(feusz_gui)
# Veusz' icons (icons/LICENSE-icons), read as SVG by Qt's icon engine
file(GLOB feusz_icons RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" CONFIGURE_DEPENDS
     "${CMAKE_CURRENT_SOURCE_DIR}/icons/*.svg")
qt_add_resources(feusz_gui "feusz_icons" PREFIX "/" FILES ${feusz_icons})
target_compile_definitions(feusz_gui PRIVATE FEUSZ_HOMEPAGE_URL="${PROJECT_HOMEPAGE_URL}")
if(FEUSZ_WITH_PYTHON)
    target_link_libraries(feusz_gui PUBLIC Feusz::python)
    target_sources(feusz_gui PRIVATE consolewindow.h consolewindow.cpp)
    target_compile_definitions(feusz_gui PRIVATE FEUSZ_WITH_PYTHON)
endif()

qt_add_executable(feusz WIN32 MACOSX_BUNDLE main.cpp)
target_link_libraries(feusz PRIVATE Feusz::gui)
target_compile_definitions(feusz PRIVATE FEUSZ_VERSION="${PROJECT_VERSION}")
feusz_set_warnings(feusz)
if(FEUSZ_WITH_PYTHON)
    feusz_copy_python_dll(feusz)
endif()

set_target_properties(feusz PROPERTIES
    MACOSX_BUNDLE_BUNDLE_NAME "Feusz"
    MACOSX_BUNDLE_GUI_IDENTIFIER "io.github.feusz.Feusz"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
)

install(TARGETS feusz BUNDLE DESTINATION . RUNTIME DESTINATION bin)
