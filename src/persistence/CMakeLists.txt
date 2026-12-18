add_library(mindweave_persistence STATIC
    database.cpp
    file_model_store.cpp
    sqlite_store.cpp
    postgres_store.cpp
    sql_repositories.cpp
)
add_library(MINDWEAVE::persistence ALIAS mindweave_persistence)

target_include_directories(mindweave_persistence
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(mindweave_persistence
    PUBLIC
        MINDWEAVE::core
        MINDWEAVE::org_model
        MINDWEAVE::sentinel
)

find_package(SQLite3 QUIET)
if(SQLite3_FOUND)
    message(STATUS "MINDWEAVE Persistence: SQLite3 ${SQLite3_VERSION} found - enabling native SQLite driver")
    target_link_libraries(mindweave_persistence PUBLIC SQLite::SQLite3)
    target_compile_definitions(mindweave_persistence PUBLIC MINDWEAVE_HAS_SQLITE3=1)
else()
    message(STATUS "MINDWEAVE Persistence: SQLite3 not found - native SQLite driver disabled")
endif()

find_package(PostgreSQL QUIET)
if(PostgreSQL_FOUND)
    message(STATUS "MINDWEAVE Persistence: PostgreSQL ${PostgreSQL_VERSION_STRING} found - enabling native libpq driver")
    target_include_directories(mindweave_persistence PUBLIC ${PostgreSQL_INCLUDE_DIRS})
    target_link_libraries(mindweave_persistence PUBLIC PostgreSQL::PostgreSQL)
    target_compile_definitions(mindweave_persistence PUBLIC MINDWEAVE_HAS_LIBPQ=1)
else()
    message(STATUS "MINDWEAVE Persistence: PostgreSQL (libpq) not found - native PostgreSQL driver disabled")
endif()
