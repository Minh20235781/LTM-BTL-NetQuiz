CC = gcc
PKG_CONFIG ?= pkg-config
CPPFLAGS += -D_POSIX_C_SOURCE=200809L -Icommon
CFLAGS ?= -std=c11 -O2 -g -Wall -Wextra -Wpedantic
LDLIBS += -pthread -lm
PG_CFLAGS = $(shell $(PKG_CONFIG) --cflags libpq)
PG_LIBS = $(shell $(PKG_CONFIG) --libs libpq)
GTK_CFLAGS = $(shell $(PKG_CONFIG) --cflags gtk+-3.0)
GTK_LIBS = $(shell $(PKG_CONFIG) --libs gtk+-3.0)
SSL_CFLAGS = $(shell $(PKG_CONFIG) --cflags openssl)
SSL_LIBS = $(shell $(PKG_CONFIG) --libs openssl)
COMMON_SRCS = common/protocol.c common/sha256.c
SERVER_SRCS = $(wildcard server/*.c) $(COMMON_SRCS)
CLIENT_SRCS = $(wildcard client/*.c) common/protocol.c
HEADERS = $(wildcard common/*.h server/*.h client/*.h)

.PHONY: all server client check-deps doctor setup test test-unit test-integration test-gui clean db-init db-seed
all: server client
server: bin/exam_server
client: bin/exam_client

check-deps:
	@command -v $(PKG_CONFIG) >/dev/null || { echo 'Install pkg-config: bash scripts/setup-ubuntu.sh'; exit 1; }
	@$(PKG_CONFIG) --exists libpq gtk+-3.0 openssl || { echo 'Missing libraries: bash scripts/setup-ubuntu.sh'; exit 1; }

bin build logs:
	mkdir -p $@

bin/exam_server: $(SERVER_SRCS) $(HEADERS) | check-deps bin logs
	$(CC) $(CPPFLAGS) $(CFLAGS) $(PG_CFLAGS) $(SSL_CFLAGS) $(SERVER_SRCS) -o $@ $(PG_LIBS) $(SSL_LIBS) $(LDLIBS)

bin/exam_client: $(CLIENT_SRCS) $(HEADERS) | check-deps bin
	$(CC) $(CPPFLAGS) $(CFLAGS) $(GTK_CFLAGS) $(CLIENT_SRCS) -o $@ $(GTK_LIBS) $(LDLIBS)

build/test_core: tests/test_core.c $(COMMON_SRCS) server/protocol_parser.c server/auth_session.c server/exam_manager.c server/admin_manager.c $(HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SSL_CFLAGS) -Iserver tests/test_core.c $(COMMON_SRCS) server/protocol_parser.c server/auth_session.c server/exam_manager.c server/admin_manager.c -o $@ $(SSL_LIBS) $(LDLIBS)

test-unit: build/test_core
	./build/test_core

test-integration: bin/exam_server
	python3 tests/test_network.py

test-gui: bin/exam_server bin/exam_client build/test_exam_gtk
	python3 tests/test_gui.py
	NO_AT_BRIDGE=1 GDK_BACKEND=x11 G_DEBUG=fatal-warnings xvfb-run -a -s "-screen 0 2048x1200x24" ./build/test_exam_gtk

test: test-unit test-integration test-gui

build/test_exam_gtk: tests/test_exam_gtk.c $(filter-out client/main.c,$(CLIENT_SRCS)) $(HEADERS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(GTK_CFLAGS) -Iclient $(filter %.c,$^) -o $@ $(GTK_LIBS) $(LDLIBS)

.PHONY: test-exam-db
test-exam-db: bin/exam_server build/test_exam_gtk
	@test -n "$$TEST_DATABASE_URL" || { echo 'Set TEST_DATABASE_URL to a disposable database'; exit 1; }
	python3 tests/test_exam_db.py --gtk

doctor:
	bash scripts/doctor.sh

setup:
	bash scripts/setup-ubuntu.sh

# Explicitly opt in: these targets modify the database selected by DATABASE_URL.
# Pass the URL through PGDATABASE to keep credentials out of process arguments.
db-init:
	@test -n "$$DATABASE_URL" || { echo 'Set DATABASE_URL first'; exit 1; }
	PGDATABASE="$$DATABASE_URL" psql -X -v ON_ERROR_STOP=1 -f db/schema.sql

db-seed:
	@test -n "$$DATABASE_URL" || { echo 'Set DATABASE_URL first'; exit 1; }
	PGDATABASE="$$DATABASE_URL" psql -X -v ON_ERROR_STOP=1 -f db/seed.sql

clean:
	rm -f bin/exam_server bin/exam_client build/test_core build/test_exam_gtk

.PHONY: test-dashboard-db
test-dashboard-db: bin/exam_server build/test_exam_gtk
	@test -n "$$TEST_DATABASE_URL" || { echo 'Set TEST_DATABASE_URL to a disposable database'; exit 1; }
	python3 tests/test_dashboard_db.py --gtk
