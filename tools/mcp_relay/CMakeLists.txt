# Builds engine_mcp, the MCP relay an agent harness starts as its server:
# it speaks MCP over standard input and output and forwards each message
# to an editor or player already serving on a loopback port, or runs a
# headless player in its place when none is (decision 0027). It links only
# core, which owns the socket, the stdin reader and the port file.

engine_add_executable_target(engine_mcp
    SOURCES
    main.cpp
    PRIVATE_DEPS
    engine_core
    # Beside engine_player, which the relay runs when no engine serves.
    RUNTIME_OUTPUT_DIRECTORY
    "${CMAKE_BINARY_DIR}"
)
