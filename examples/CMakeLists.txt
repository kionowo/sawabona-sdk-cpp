# cmake -S examples -B build -DCMAKE_PREFIX_PATH=/path/to/sawabona-sdk-cpp-<version>-<target>
# cmake --build build && ./build/sawabona_smoke
cmake_minimum_required(VERSION 3.16)
project(sawabona_smoke LANGUAGES C CXX)

find_package(SawabonaSdkCpp 0.1 REQUIRED)

add_executable(sawabona_smoke sawabona_smoke.cpp)
target_link_libraries(sawabona_smoke PRIVATE SawabonaSdkCpp::sawabona_cpp)
