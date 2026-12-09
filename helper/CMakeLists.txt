# ztodo-update-helper: the root half of the Linux in-app update, started
# through pkexec (core/UpdateInstall.hpp). Installed by the .deb to
# /usr/libexec/ztodo/ (cmake/Packaging.cmake).
add_executable(ztodo-update-helper main.cpp)
target_link_libraries(ztodo-update-helper PRIVATE ztodo_core)
ztodo_set_warnings(ztodo-update-helper)
