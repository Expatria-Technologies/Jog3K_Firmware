# Builds and tests the hardware independent part of the firmware on a PC (Linux or macOS).
#   make            all tests, needs Python 3.10 with pyserial for the last one
#   make unit       only the C++ tests

SRC := ../../src
PARSER := ../../lib/grblHAL_MessageParser
BUILD ?= build

CFLAGS += -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined
CPPFLAGS += -DPARSER_SERIAL_ENABLE -I$(SRC) -I$(PARSER) -MMD
CXXFLAGS += -std=gnu++17

LOGIC := $(addprefix $(BUILD)/,controls.o arrow_jog.o wheel_jog.o tx_queue.o grbl_messages.o)
TESTS := $(addprefix $(BUILD)/,test_wheel_jog test_controls)

.PHONY: all unit messages clean

all: unit messages

unit: $(TESTS)
	$(BUILD)/test_wheel_jog data
	$(BUILD)/test_controls

messages: $(BUILD)/virtual_pendant
	python3 ../../../Python_Host/jog3k_test.py --virtual $(BUILD)/virtual_pendant --check

$(BUILD)/test_%: $(BUILD)/test_%.o $(LOGIC)
	$(CXX) $(CFLAGS) $^ -o $@

$(BUILD)/virtual_pendant: $(BUILD)/virtual_pendant.o $(BUILD)/grbl_link.o $(BUILD)/parser.o $(LOGIC)
	$(CXX) $(CFLAGS) $^ -o $@

$(BUILD)/%.o: %.cpp | $(BUILD)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(CFLAGS) -c $< -o $@

$(BUILD)/%.o: $(SRC)/%.cpp | $(BUILD)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(CFLAGS) -c $< -o $@

$(BUILD)/parser.o: $(PARSER)/parser.c | $(BUILD)
	$(CC) $(CPPFLAGS) -std=gnu11 -g -w -fsanitize=address,undefined -c $< -o $@

$(BUILD):
	mkdir -p $@

clean:
	rm -rf $(BUILD)

.PRECIOUS: $(BUILD)/%.o
-include $(wildcard $(BUILD)/*.d)
