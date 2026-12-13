"""Start the C17 harness in place, preserving signals and the environment."""
import os

def serve():
    os.execl("./hyperion", "hyperion")
