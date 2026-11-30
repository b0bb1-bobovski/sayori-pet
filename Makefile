CC      ?= gcc
CFLAGS  += -O2 -Wall -Wextra $(shell pkg-config --cflags gtk+-3.0 x11 xext)
LIBS     = $(shell pkg-config --libs gtk+-3.0 x11 xext) -lm

SRC_DIR   = src
ASSET_DIR = assets
BUILD_DIR = build
TARGET    = sayori_pet

SPRITE_SRC = $(ASSET_DIR)/sayori_chibi.png
SPRITE_HDR = $(BUILD_DIR)/sayori_sprite.h
SPRITE_H   = 220

all: $(TARGET)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(SPRITE_HDR): $(SPRITE_SRC) tools/sprite_to_header.py | $(BUILD_DIR)
	python3 tools/sprite_to_header.py $(SPRITE_SRC) $(SPRITE_HDR) $(SPRITE_H)

$(TARGET): $(SRC_DIR)/main.c $(SPRITE_HDR)
	$(CC) $(CFLAGS) -I$(BUILD_DIR) $(SRC_DIR)/main.c -o $(TARGET) $(LIBS)

run: $(TARGET)
	./$(TARGET)

clean:
	rm -rf $(BUILD_DIR) $(TARGET)

.PHONY: all run clean
