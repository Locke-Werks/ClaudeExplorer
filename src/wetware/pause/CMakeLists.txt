wet_library(wet_pause
    SOURCES
        cover.cpp
        cover_watch.cpp
        pause.cpp
        system_state.cpp
        window_facts.cpp
    LINK user32 gdi32 dwmapi powrprof wtsapi32
)
