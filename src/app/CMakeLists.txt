add_executable(mindweave_core_host
    main.cpp
)

target_link_libraries(mindweave_core_host
    PRIVATE
        MINDWEAVE::ecosystem
)

set_target_properties(mindweave_core_host PROPERTIES
    OUTPUT_NAME "mindweave-core-host"
)
