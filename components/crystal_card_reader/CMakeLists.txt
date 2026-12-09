idf_component_register(
    SRCS "src/card_reader_app.cpp" "src/card_frame_parser.cpp"
    INCLUDE_DIRS "include"
    REQUIRES crystal_app
    PRIV_REQUIRES log
)
