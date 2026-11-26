# SPDX-FileCopyrightText: 2026 Thomas Kastenholz
# SPDX-License-Identifier: LGPL-2.1-or-later

# Which notification URLs the Notifications plugin offers to open (header only).
kiot_add_test(notificationurltest notificationurltest.cpp LINK_LIBRARIES Qt6::Core)
target_include_directories(notificationurltest PRIVATE ${PROJECT_SOURCE_DIR}/Plugins/Notifications)

# Notifications Home Assistant replaces and clears by tag, against a fake notification server.
find_package(Qt6 REQUIRED COMPONENTS DBus Gui)
find_package(KF6 REQUIRED COMPONENTS Config)
kiot_add_test(taggednotificationstest taggednotificationstest.cpp ${PROJECT_SOURCE_DIR}/Plugins/Notifications/taggednotifications.cpp
              LINK_LIBRARIES Qt6::DBus Qt6::Gui KF6::ConfigCore)
target_include_directories(taggednotificationstest PRIVATE ${PROJECT_SOURCE_DIR}/Plugins/Notifications)
