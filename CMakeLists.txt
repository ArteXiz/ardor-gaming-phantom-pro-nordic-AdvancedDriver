cmake_minimum_required(VERSION 3.21)
project(ArdorPhantomPro LANGUAGES CXX)

if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "Build with MSVC for Windows x64.")
endif()

add_executable(ArdorPhantomPro WIN32 app.cpp mouse.cpp theme.cpp install.cpp updates.cpp guide.cpp icons.rc)
target_compile_features(ArdorPhantomPro PRIVATE cxx_std_20)
target_compile_definitions(ArdorPhantomPro PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00)
target_compile_options(ArdorPhantomPro PRIVATE /W4 /WX /utf-8 /permissive-
  $<$<CONFIG:Release>:/GR-;/O1;/Ob1;/Os;/Gy;/Gw;/Zc:inline>)
set_property(TARGET ArdorPhantomPro PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET ArdorPhantomPro PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
target_link_options(ArdorPhantomPro PRIVATE
  /MANIFEST:EMBED /MANIFESTUAC:NO "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/app.manifest"
  $<$<CONFIG:Release>:/OPT:REF;/OPT:ICF=10;/LTCG;/NOCOFFGRPINFO;/DEBUG:NONE>)
set_property(TARGET ArdorPhantomPro APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/app.manifest")
target_link_libraries(ArdorPhantomPro PRIVATE hid setupapi comctl32 comdlg32 shell32 user32 gdi32 advapi32 dwmapi gdiplus uxtheme ole32 uuid version winhttp runtimeobject)

option(ARDOR_FULL_TESTS "Include exhaustive offline tests in --self-test" OFF)
if(ARDOR_FULL_TESTS)
  target_compile_definitions(ArdorPhantomPro PRIVATE ARDOR_FULL_TESTS)
endif()
