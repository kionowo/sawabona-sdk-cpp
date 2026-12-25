# find_package(SawabonaSdkCpp) for an extracted sawabona-sdk-cpp release
# archive.
#
#   cmake -DCMAKE_PREFIX_PATH=/path/to/sawabona-sdk-cpp-<version>-<target> ...
#
# Imported target:
#   SawabonaSdkCpp::sawabona_cpp   the C++ facade (static library, C++17),
#                                  linked against SawabonaSdk::sawabona
#
# The C SDK it wraps is the one shipped in this archive (lib/cmake/SawabonaSdk),
# with its targets SawabonaSdk::sawabona, SawabonaSdk::proof_ffi and
# SawabonaSdk::proof_ffi_static. Set SAWABONA_SDK_STATIC_KERNEL to ON before
# find_package to link the static kernel instead of the shared one.

get_filename_component(_sawabona_cpp_prefix "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)

include(CMakeFindDependencyMacro)
find_dependency(SawabonaSdk CONFIG
  PATHS "${_sawabona_cpp_prefix}/lib/cmake/SawabonaSdk" NO_DEFAULT_PATH)

if(NOT TARGET SawabonaSdkCpp::sawabona_cpp)
  add_library(SawabonaSdkCpp::sawabona_cpp STATIC IMPORTED)
  set_target_properties(SawabonaSdkCpp::sawabona_cpp PROPERTIES
    IMPORTED_LOCATION "${_sawabona_cpp_prefix}/lib/libsawabona_cpp.a"
    IMPORTED_LINK_INTERFACE_LANGUAGES "CXX"
    INTERFACE_INCLUDE_DIRECTORIES "${_sawabona_cpp_prefix}/include"
    INTERFACE_COMPILE_FEATURES "cxx_std_17"
    INTERFACE_LINK_LIBRARIES "SawabonaSdk::sawabona")
endif()
unset(_sawabona_cpp_prefix)
