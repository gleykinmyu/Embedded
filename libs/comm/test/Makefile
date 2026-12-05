# comm unit-тесты (Job, кадр, транспорт)
#
#   make -C libs/comm/test
#   make -C libs/comm/test job-check

CXX      ?= c++
STRICT   := -std=c++17 -Wall -Wextra -Werror -fno-exceptions -fno-rtti \
	-I../.. -I../../Interfaces -I../../bitsery/include -I../../../PUMS/Console/src

BUILD := build

.PHONY: all job-check wire-check stack-check clean

all: job-check wire-check stack-check

job-check: | $(BUILD)
	$(CXX) $(STRICT) -O0 -g -o $(BUILD)/job_check job_check.cpp
	$(BUILD)/job_check
	$(CXX) $(STRICT) -O2 -DNDEBUG -o $(BUILD)/job_check_rel job_check.cpp
	$(BUILD)/job_check_rel
	$(CXX) $(STRICT) -O0 -g -fsanitize=address,undefined -fno-omit-frame-pointer -o $(BUILD)/job_check_san job_check.cpp
	$(BUILD)/job_check_san

wire-check: | $(BUILD)
	$(CXX) $(STRICT) -O0 -g -o $(BUILD)/frame_check frame_check.cpp
	$(BUILD)/frame_check
	$(CXX) $(STRICT) -O2 -DNDEBUG -o $(BUILD)/frame_check_rel frame_check.cpp
	$(BUILD)/frame_check_rel
	$(CXX) $(STRICT) -O0 -g -fsanitize=address,undefined -fno-omit-frame-pointer -o $(BUILD)/frame_check_san frame_check.cpp
	$(BUILD)/frame_check_san

stack-check: | $(BUILD)
	$(CXX) $(STRICT) -O0 -g -o $(BUILD)/stack_check stack_check.cpp
	$(BUILD)/stack_check
	$(CXX) $(STRICT) -O2 -DNDEBUG -o $(BUILD)/stack_check_rel stack_check.cpp
	$(BUILD)/stack_check_rel
	$(CXX) $(STRICT) -O0 -g -fsanitize=address,undefined -fno-omit-frame-pointer -o $(BUILD)/stack_check_san stack_check.cpp
	$(BUILD)/stack_check_san

$(BUILD):
	mkdir -p $(BUILD)

clean:
	rm -rf $(BUILD)
