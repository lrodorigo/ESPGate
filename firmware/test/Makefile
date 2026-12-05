SRC = ../components/gate_controller
BUILD = build

test: $(BUILD)/test_gate_logic
	./$(BUILD)/test_gate_logic

$(BUILD)/test_gate_logic: test_gate_logic.cpp $(SRC)/gate_logic.cpp $(SRC)/gate_logic.h $(SRC)/gate_settings.h
	mkdir -p $(BUILD)
	$(CXX) -std=c++17 -Wall -Wextra -I$(SRC) test_gate_logic.cpp $(SRC)/gate_logic.cpp -o $@

clean:
	rm -rf $(BUILD)

.PHONY: test clean
