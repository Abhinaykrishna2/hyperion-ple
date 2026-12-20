CFLAGS := -std=c17 -D_POSIX_C_SOURCE=200809L -O2 -Wall -Wextra -Wpedantic -pthread
hyperion: agent.c server.c mcp.c util.c channel.c model.c hyperion.h channel.h ple.h
	$(CC) $(CFLAGS) $(filter %.c,$^) -o $@ -lcivetweb -lcjson -lcurl -lcrypto -lm -pthread -Wl,-rpath,'$$ORIGIN'

.PHONY: bundle
bundle: hyperion
	cp -L /usr/lib/x86_64-linux-gnu/libcivetweb.so.1 /usr/lib/x86_64-linux-gnu/libcjson.so.1 .

joins: tests/join.c agent.c mcp.c util.c channel.c model.c hyperion.h channel.h ple.h
	$(CC) $(CFLAGS) $< mcp.c util.c channel.c model.c -o $@ -lcjson -lcurl -lcrypto -lm -pthread

.PHONY: test
test: hyperion joins transport
	./joins
	./transport

transport: tests/transport.c util.c model.c hyperion.h
	$(CC) $(CFLAGS) $(filter %.c,$^) -o $@ -lcivetweb -lcjson -lcurl -pthread

live: tests/live.c
	$(CC) $(CFLAGS) $< -o $@ -lcivetweb -lcjson

delivery: tests/delivery.c agent.c mcp.c util.c channel.c model.c hyperion.h channel.h ple.h
	$(CC) $(CFLAGS) $(filter %.c,$^) -o $@ -lcjson -lcurl -lcrypto -lm -pthread
