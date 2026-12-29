wet_library(wet_shell
    SOURCES
        menu.cpp
        settings.cpp
        settings_window.cpp
        shell.cpp
        system.cpp
        theme.cpp
        tray_icon.cpp
    LINK
        cx_core
        advapi32 comctl32 dwmapi gdi32 gdiplus ole32 oleacc oleaut32 runtimeobject shcore shell32
        user32 uxtheme
)
