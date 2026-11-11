# make-icons: renders resources/icons/plumacode.svg to PNG, .ico and a macOS iconset.
# Run through scripts/make-icons.sh after changing the SVG.
qt_add_executable(make-icons main.cpp)
target_link_libraries(make-icons PRIVATE Qt6::Gui Qt6::Svg)
set_target_properties(make-icons PROPERTIES MACOSX_BUNDLE FALSE WIN32_EXECUTABLE FALSE)
