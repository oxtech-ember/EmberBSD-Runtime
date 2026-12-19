cmake_minimum_required(VERSION 3.22)
project(ivpurt CXX)

set(NPU_ELF_SOURCE_DIR "" CACHE PATH
    "Source tree of openvinotoolkit/npu_compiler_elf (see README.md)")
set(EMBERBSD_SYS_DIR "" CACHE PATH
    "sys directory of the EmberBSD sources; empty builds the tests only")
if(NOT EXISTS "${NPU_ELF_SOURCE_DIR}/loader/include/vpux_headers")
	message(FATAL_ERROR "set NPU_ELF_SOURCE_DIR")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_subdirectory("${NPU_ELF_SOURCE_DIR}" npu_elf EXCLUDE_FROM_ALL)
# The loader misses an include with libc++.
target_compile_options(npu_elf PRIVATE -include string)

add_library(ivpurt_common OBJECT ivpurt.cpp)
set_target_properties(ivpurt_common PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_options(ivpurt_common PRIVATE -Wall -Wextra)
target_include_directories(ivpurt_common PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(ivpurt_common SYSTEM PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/intel/include)
target_link_libraries(ivpurt_common PUBLIC npu_elf)

enable_testing()
add_executable(test_runtime tests/test_runtime.cpp)
target_compile_options(test_runtime PRIVATE -Wall -Wextra)
target_link_libraries(test_runtime PRIVATE ivpurt_common)
add_test(NAME runtime COMMAND test_runtime)

if(EMBERBSD_SYS_DIR)
	add_library(ivpurt SHARED ivpurt_ivpu.cpp)
	target_compile_options(ivpurt PRIVATE -Wall -Wextra
	    -idirafter "${EMBERBSD_SYS_DIR}")
	target_link_libraries(ivpurt PRIVATE ivpurt_common)
	add_executable(ivpurun ivpurun.cpp)
	target_compile_options(ivpurun PRIVATE -Wall -Wextra)
	target_link_libraries(ivpurun PRIVATE ivpurt)
	install(TARGETS ivpurt ivpurun)
	install(FILES ivpurt.h DESTINATION include)
endif()
