cmake_minimum_required(VERSION 3.20)

project(windowcolorscheme VERSION 0.1.0 LANGUAGES CXX)

set(QT_MIN_VERSION "6.8")
set(KF6_MIN_VERSION "6.0")

find_package(ECM ${KF6_MIN_VERSION} REQUIRED NO_MODULE)
set(CMAKE_MODULE_PATH ${ECM_MODULE_PATH})

include(FeatureSummary)
include(KDEInstallDirs)
include(KDECMakeSettings)
include(KDECompilerSettings NO_POLICY_SCOPE)

find_package(Qt6 ${QT_MIN_VERSION} CONFIG REQUIRED COMPONENTS Core DBus Gui Quick Widgets)
find_package(KF6 ${KF6_MIN_VERSION} REQUIRED COMPONENTS Config CoreAddons)
find_package(KWin REQUIRED COMPONENTS kwin)

kcoreaddons_add_plugin(windowcolorscheme INSTALL_NAMESPACE "kwin/plugins")
target_sources(windowcolorscheme PRIVATE
    src/main.cpp
    src/windowcolorscheme.cpp
    src/windowcolorscheme.h
    src/colorutils.cpp
    src/colorutils.h
)
target_compile_features(windowcolorscheme PRIVATE cxx_std_20)
if(KWin_VERSION VERSION_GREATER_EQUAL "6.7.0")
    target_compile_definitions(windowcolorscheme PRIVATE WCS_SCENE_OWNED_BY_APPLICATION=1)
endif()
if(KWin_VERSION VERSION_GREATER_EQUAL "6.8.0")
    target_compile_definitions(windowcolorscheme PRIVATE WCS_RENDERER_PER_DEVICE=1)
endif()
target_link_libraries(windowcolorscheme PRIVATE
    KWin::kwin
    KF6::ConfigCore
    KF6::CoreAddons
    Qt6::Core
    Qt6::Gui
)

if(BUILD_TESTING)
    enable_testing()
    find_package(Qt6 ${QT_MIN_VERSION} CONFIG REQUIRED COMPONENTS Test)

    add_executable(colorutils_test
        tests/colorutils_test.cpp
        src/colorutils.cpp
        src/colorutils.h
    )
    target_compile_features(colorutils_test PRIVATE cxx_std_20)
    target_include_directories(colorutils_test PRIVATE src)
    target_link_libraries(colorutils_test PRIVATE Qt6::Core Qt6::Gui Qt6::Test)
    add_test(NAME colorutils_test COMMAND colorutils_test)
endif()

feature_summary(WHAT ALL FATAL_ON_MISSING_REQUIRED_PACKAGES)
