cmake_minimum_required(VERSION 3.18)
project(linrad_avm_rx LANGUAGES C CXX)
set(AVM_COMPONENT_DIR "" CACHE PATH "AVM component checkout")
add_subdirectory("${AVM_COMPONENT_DIR}" modem)
# Connect the engine's decoded symbols directly to our binary monitor. The
# standalone AVM GUI instead gates its base64 log output with a global file.
set(engine "${AVM_SOURCE_DIR}/avm/c++/rx_engine.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${engine}")
file(READ "${engine}" engine_source)
set(upstream_emit "emit_constellation(r.constellation);")
string(FIND "${engine_source}" "${upstream_emit}" emit_position)
if(emit_position EQUAL -1)
    message(FATAL_ERROR "AVM receiver constellation interface has changed")
endif()
string(REPLACE "${upstream_emit}"
    "linrad_avm_symbols(log_sink().user, r.constellation.data(), r.constellation.size());"
    engine_source "${engine_source}")
set(local_engine "${CMAKE_CURRENT_BINARY_DIR}/linrad_rx_engine.cpp")
file(CONFIGURE OUTPUT "${local_engine}" CONTENT
    "#include <complex>
void linrad_avm_symbols(void*, const std::complex<double>*, std::size_t);
${engine_source}" @ONLY)
get_target_property(modem_sources avm_vu SOURCES)
list(REMOVE_ITEM modem_sources "${engine}")
list(APPEND modem_sources "${local_engine}")
set_property(TARGET avm_vu PROPERTY SOURCES "${modem_sources}")

add_executable(avm_worker worker.cpp playback.cpp "${AVM_SOURCE_DIR}/avm/c++/framing.cpp"
    "${AVM_SOURCE_DIR}/avm/c++/wavelet_core.cpp")
target_include_directories(avm_worker PRIVATE "${AVM_SOURCE_DIR}/avm/c++")
target_compile_features(avm_worker PRIVATE cxx_std_17)
target_link_libraries(avm_worker PRIVATE avm_sh)

target_compile_options(avm_worker PRIVATE -ffp-contract=off -fno-fast-math)
if(CMAKE_CROSSCOMPILING AND WIN32)
    target_include_directories(avm_worker PRIVATE "${AVM_WINDOWS_SDK}/include")
    foreach(lib avformat avcodec avutil opus codec2)
        target_link_libraries(avm_worker PRIVATE "${AVM_WINDOWS_SDK}/lib/lib${lib}.dll.a")
    endforeach()
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(PLAYER REQUIRED IMPORTED_TARGET libavformat libavcodec libavutil opus)
    find_library(CODEC2_LIBRARY NAMES codec2 libcodec2.so.1.2 libcodec2.so.1.0 REQUIRED)
    target_link_libraries(avm_worker PRIVATE PkgConfig::PLAYER "${CODEC2_LIBRARY}")
endif()
