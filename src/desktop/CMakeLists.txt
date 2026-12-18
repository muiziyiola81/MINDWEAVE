set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

if(COMMAND qt_standard_project_setup)
    qt_standard_project_setup()
endif()

add_executable(mindweave_desktop WIN32
    main.cpp
)

qt_add_qml_module(mindweave_desktop
    URI Mindweave.Desktop
    VERSION 0.2
    RESOURCE_PREFIX /
    NO_CACHEGEN
    QML_FILES
        qml/Main.qml
)

target_link_libraries(mindweave_desktop
    PRIVATE
        MINDWEAVE::foundation
        MINDWEAVE::ecosystem
        MINDWEAVE::network
        Qt6::Core
        Qt6::Gui
        Qt6::Qml
        Qt6::Quick
)

set_target_properties(mindweave_desktop PROPERTIES
    OUTPUT_NAME "mindweave"
)

install(TARGETS mindweave_desktop
    RUNTIME DESTINATION bin
)
