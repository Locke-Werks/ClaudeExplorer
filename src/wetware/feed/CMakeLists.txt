wet_library(wet_feed
    SOURCES
        clean_text.cpp
        feed.cpp
        hook_logs.cpp
        records.cpp
        scene_keeper.cpp
        transcript_scan.cpp
    LINK wet_scene cx_sessions
)
