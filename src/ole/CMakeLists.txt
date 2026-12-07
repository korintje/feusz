# Feusz plots as OLE objects (plan §7.5 stage 3): a Windows-only
# technical prototype with ActiveQt. Never registered when building:
# run `feusz_ole -regserverperuser` (and -unregserverperuser) by hand.
find_package(Qt6 6.8 REQUIRED COMPONENTS AxServer)

add_library(feusz_oleplot STATIC oleplot.h oleplot.cpp)
add_library(Feusz::oleplot ALIAS feusz_oleplot)
target_link_libraries(feusz_oleplot PUBLIC Feusz::render Qt6::Widgets)
target_include_directories(feusz_oleplot PUBLIC "${PROJECT_SOURCE_DIR}/src")
feusz_set_warnings(feusz_oleplot)

# (the executable, with its type library made by Qt's idc and put into it
# in place of feusz_ole.rc's: without an rc file idc leaves the library
# beside the build, where registering cannot find it)
qt6_add_axserver_executable(feusz_ole main.cpp feusz_ole.rc NO_AX_SERVER_REGISTRATION)
target_link_libraries(feusz_ole PRIVATE Feusz::oleplot)
feusz_set_warnings(feusz_ole)
