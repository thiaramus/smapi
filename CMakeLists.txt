cmake_minimum_required(VERSION 2.8...3.19)

find_program(CCACHE_PROGRAM ccache)
if(CCACHE_PROGRAM)
    set_property(GLOBAL PROPERTY RULE_LAUNCH_COMPILE "${CCACHE_PROGRAM}")
endif()

PROJECT(smapi C)
set(smapi_VERSION 2.5.0)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

include(GNUInstallDirs)

option(BUILD_SHARED_LIBS "Build shared libs" ON)
option(WITH_SQLITE "Enable MSGTYPE_SQLITE (.sq3) support" ON)

if(CMAKE_BUILD_TYPE MATCHES Debug)
  set(CMAKE_CONFIGURATION_TYPES "Debug" CACHE STRING "My multi config types" FORCE)
  ADD_DEFINITIONS(-g -DDEBUG -D_DEBUG)
else(CMAKE_BUILD_TYPE MATCHES Debug)
  set(CMAKE_CONFIGURATION_TYPES "Release" CACHE STRING "My multi config types" FORCE)
  ADD_DEFINITIONS(-DNDEBUG)
endif(CMAKE_BUILD_TYPE MATCHES Debug)

if (MSVC)
  if (BUILD_SHARED_LIBS)
    ADD_DEFINITIONS(-D_DLL -D_MAKE_DLL)
  else()
    set(CompilerFlags
      CMAKE_CXX_FLAGS
      CMAKE_CXX_FLAGS_DEBUG
      CMAKE_CXX_FLAGS_RELEASE
      CMAKE_C_FLAGS
      CMAKE_C_FLAGS_DEBUG
      CMAKE_C_FLAGS_RELEASE
    )
    foreach(CompilerFlag ${CompilerFlags})
      string(REPLACE "/MD" "/MT" ${CompilerFlag} "${${CompilerFlag}}")
    endforeach()
  endif()
  set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/../out/lib")
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/../out/bin")
  ADD_DEFINITIONS(-DWIN32 -D_WINDOWS -D_CONSOLE -D_CRT_SECURE_NO_WARNINGS)
  include_directories("${CMAKE_CURRENT_SOURCE_DIR};${CMAKE_CURRENT_SOURCE_DIR}/smapi;${CMAKE_CURRENT_SOURCE_DIR}/../huskylib")
  if(CMAKE_BUILD_TYPE MATCHES Debug)
    list( APPEND CMAKE_FIND_ROOT_PATH "${CMAKE_CURRENT_SOURCE_DIR}/../out/lib/Debug" )
  else(CMAKE_BUILD_TYPE MATCHES Debug)
    list( APPEND CMAKE_FIND_ROOT_PATH "${CMAKE_CURRENT_SOURCE_DIR}/../out/lib/Release" )
  endif(CMAKE_BUILD_TYPE MATCHES Debug)
else ()
  include_directories("smapi")
  ADD_DEFINITIONS(-DHAS_SIGNAL_H)
  ADD_DEFINITIONS(-Wall -DUNIX)
endif (MSVC)


find_library(husky_LIB NAMES husky PATHS "${CMAKE_FIND_ROOT_PATH}")
set(HAVE_SQLITE 0)
set(SQLITE3_LIBRARIES "")
set(SQ3_MIN_SQLITE_VERSION "3.37.0")
if(WITH_SQLITE)
  find_package(SQLite3 QUIET)
  if(TARGET SQLite3::SQLite3)
    set(SQLITE3_LIBRARIES SQLite3::SQLite3)
    set(HAVE_SQLITE 1)
  elseif(TARGET SQLite::SQLite3)
    set(SQLITE3_LIBRARIES SQLite::SQLite3)
    set(HAVE_SQLITE 1)
  else()
    find_path(SQLite3_INCLUDE_DIRS sqlite3.h)
    find_library(SQLITE3_LIBRARIES NAMES sqlite3)
    if(SQLite3_INCLUDE_DIRS AND SQLITE3_LIBRARIES)
      set(HAVE_SQLITE 1)
    else()
      set(SQLITE3_LIBRARIES "")
      message(WARNING "SQLite3 development headers and library not found; building without MSGTYPE_SQLITE (.sq3) support")
    endif()
  endif()
  if(HAVE_SQLITE)
    if(NOT SQLite3_VERSION AND SQLite3_INCLUDE_DIRS AND EXISTS "${SQLite3_INCLUDE_DIRS}/sqlite3.h")
      file(STRINGS "${SQLite3_INCLUDE_DIRS}/sqlite3.h" _sq3_ver_line
           REGEX "^#define[ \t]+SQLITE_VERSION[ \t]+\"")
      if(_sq3_ver_line MATCHES "\"([0-9]+\\.[0-9]+(\\.[0-9]+)?)\"")
        set(SQLite3_VERSION "${CMAKE_MATCH_1}")
      endif()
    endif()
    if(SQLite3_VERSION AND SQLite3_VERSION VERSION_LESS "${SQ3_MIN_SQLITE_VERSION}")
      message(WARNING "SQLite3 ${SQLite3_VERSION} found, but >= ${SQ3_MIN_SQLITE_VERSION} is required for STRICT tables; building without MSGTYPE_SQLITE (.sq3) support")
      set(HAVE_SQLITE 0)
      set(SQLITE3_LIBRARIES "")
    endif()
  endif()
endif()
if(HAVE_SQLITE)
  ADD_DEFINITIONS(-DHAS_SQLITE)
  if(SQLite3_INCLUDE_DIRS)
    include_directories(${SQLite3_INCLUDE_DIRS})
  endif()
endif()

message("-------------------------")
message("System            : ${CMAKE_SYSTEM_NAME} ${CMAKE_SYSTEM_VERSION}")
message("Compiler          : ${CMAKE_C_COMPILER_ID} ${CMAKE_C_COMPILER_VERSION}")
message("Prefix            : ${CMAKE_INSTALL_PREFIX} (run \"cmake . -DCMAKE_INSTALL_PREFIX:PATH=/other\" for other prefix)")
message("libhusky          : ${husky_LIB}")
message("SQLite3           : ${HAVE_SQLITE} (${SQLite3_VERSION})")
message("Build shared      : ${BUILD_SHARED_LIBS}")
message("Build type        : ${CMAKE_CONFIGURATION_TYPES}")
message("-------------------------")

SET(smapi_SOURCES src/api_jam.c
  src/api_sdm.c
  src/msgapi.c
  src/sq_area.c
  src/sq_hash.c
  src/sq_help.c
  src/sq_idx.c
  src/sq_kill.c
  src/sq_lock.c
  src/sq_misc.c
  src/sq_msg.c
  src/sq_read.c
  src/sq_uid.c
  src/sq_write.c
  src/structrw.c
)
if(HAVE_SQLITE)
  list(APPEND smapi_SOURCES
    src/sq3_area.c
    src/sq3_link.c
    src/sq3_meta.c
    src/sq3_pack.c
    src/sq3_read.c
    src/sq3_schema.c
    src/sq3_sort.c
    src/sq3_subf.c
    src/sq3_write.c
    src/sq3_xmsg.c
  )
endif()

SET(smapi_HEADERS smapi/api_brow.h
  smapi/apidebug.h
  smapi/api_jam.h
  smapi/api_jamp.h
  smapi/api_sdm.h
  smapi/api_sdmp.h
  smapi/api_sq.h
  smapi/api_sq3.h
  smapi/api_sqp.h
  smapi/msgapi.h
  smapi/old_msg.h
)

ADD_LIBRARY(smapi ${smapi_SOURCES})
set_target_properties(smapi PROPERTIES VERSION ${smapi_VERSION})
set_target_properties(smapi PROPERTIES PUBLIC_HEADER "${smapi_HEADERS}")
target_link_libraries(smapi ${husky_LIB} ${SQLITE3_LIBRARIES})
if (NOT MSVC)
  INSTALL(TARGETS smapi
    RUNTIME DESTINATION bin
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    PUBLIC_HEADER DESTINATION include/smapi
  )
  set(CPACK_GENERATOR ${CPACK_GENERATOR} TGZ)
endif (NOT MSVC)

set (CPACK_PACKAGE_VERSION_MAJOR "2")
set (CPACK_PACKAGE_VERSION_MINOR "5")
execute_process(COMMAND git log -1 --date=short --format=format:%cd ${CMAKE_CURRENT_SOURCE_DIR}/smapi/*.h ${CMAKE_CURRENT_SOURCE_DIR}/src/*.c
  OUTPUT_VARIABLE CPACK_PACKAGE_VERSION_PATCH)
file(WRITE cvsdate.h "char cvs_date[]=\"${CPACK_PACKAGE_VERSION_PATCH}\";")
string(REGEX REPLACE "-" "" CPACK_PACKAGE_VERSION_PATCH ${CPACK_PACKAGE_VERSION_PATCH})
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS       ON)
set(CPACK_DEBIAN_PACKAGE_GENERATE_SHLIBS ON)
set(CPACK_DEBIAN_PACKAGE_GENERATE_SHLIBS_POLICY ">=")
INCLUDE(CPack)
