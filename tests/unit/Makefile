# Host unit tests for the platform-independent SCHC modules.
#   make -C tests/unit         build and run
#   make -C tests/unit clean
SCHC_DIR = ../../src/schc
BUILD    = build
CC      ?= gcc
CFLAGS  += -std=c11 -Wall -Wextra -Werror -O1 -g -I$(SCHC_DIR) -DSCHC_HOST
CFLAGS  += -fsanitize=address,undefined -fno-omit-frame-pointer

SRCS = $(SCHC_DIR)/schc_bitbuf.c $(SCHC_DIR)/schc_rules.c $(SCHC_DIR)/schc_comp.c \
       $(SCHC_DIR)/schc_frag.c $(SCHC_DIR)/schc_tsch_if.c $(SCHC_DIR)/schc.c \
       test_schc.c

all: run

$(BUILD)/test_schc: $(SRCS) $(wildcard $(SCHC_DIR)/*.h)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(SRCS)

run: $(BUILD)/test_schc
	./$(BUILD)/test_schc

clean:
	rm -rf $(BUILD)

.PHONY: all run clean
