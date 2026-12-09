# Copyright (C) 2026 Menlo Systems GmbH, author Arno Rehn <a.rehn@menlosystems.com>
# SPDX-License-Identifier: BSD-3-Clause

if(NOT QT_BUILD_STANDALONE_TESTS AND NOT QT_BUILDING_QT)
    cmake_minimum_required(VERSION 3.16)
    project(tst_qwebchannelobjectadapter LANGUAGES CXX)
    find_package(Qt6BuildInternals REQUIRED COMPONENTS STANDALONE_TEST)
endif()

qt_internal_add_test(tst_qwebchannelobjectadapter
    SOURCES
        tst_qwebchannelobjectadapter.cpp
    LIBRARIES
        Qt::WebChannel
)
