# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)
project(csol_remote_motion LANGUAGES CXX)
add_executable(csol_remote_motion main.cpp)
target_compile_features(csol_remote_motion PRIVATE cxx_std_20)
enable_testing()
add_test(NAME remote_motion COMMAND csol_remote_motion)
