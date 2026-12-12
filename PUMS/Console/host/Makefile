# Host SMCP: bus + node (one Terminal = one Node)
#
#   make -C host
#   ./host/run_mesh.sh            # bus + 2 empty nodes (assign id in each)
#   open host/SMCP\ Bus.command   # macOS double-click

ROOT      := $(abspath ..)
EMBEDDED  := $(abspath $(ROOT)/../..)
SMCP_SRC  := $(EMBEDDED)/libs/smcp/smcp
SEG_SRC   := $(EMBEDDED)/libs/smcp/segment
IFACES    := $(EMBEDDED)/libs/Interfaces

CXX       ?= clang++
CXXFLAGS  := -std=c++17 -Wall -Wextra -O0 -g \
	-DSMCP_DEBUG \
	-DSMCP_TRACE_LINK \
	-I$(IFACES) \
	-I$(EMBEDDED)/libs \
	-I$(EMBEDDED)/libs/bitsery/include \
	-I$(EMBEDDED)/libs/smcp \
	-I$(EMBEDDED)/libs/showFile \
	-I$(ROOT)/src \
	-I.

BUILD     := build
BUS       := $(BUILD)/smcp_bus
NODE      := $(BUILD)/smcp_node

SMCP_OBJS := \
	$(BUILD)/ilink.o \
	$(BUILD)/can_link.o \
	$(BUILD)/message.o \
	$(BUILD)/multi_byte.o \
	$(BUILD)/node.o \
	$(BUILD)/session.o \
	$(BUILD)/link_hb.o \
	$(BUILD)/reply_wnd.o \
	$(BUILD)/tagged_ops.o \
	$(BUILD)/debug.o

CHECK     := $(BUILD)/smcp_check
SEGMENT   := $(BUILD)/segment_check

PUMS_SMCP := $(ROOT)/src/smcp
MEM_TEST  := $(EMBEDDED)/libs/mem/test
COMM_TEST := $(EMBEDDED)/libs/comm/test
SMCP_TEST := $(EMBEDDED)/libs/smcp/test

.PHONY: all clean dirs bus node check pool-check mem-check job-check \
	wire-check transport-check layers-check segment-check frame-check proto-check base-check \
	arp-check hb-check msb-check

all: dirs bus node $(CHECK) $(SEGMENT)

bus: dirs $(BUS)
node: dirs $(NODE)

dirs:
	@mkdir -p $(BUILD)

# object files need build/ to exist (parallel make after clean)
$(SMCP_OBJS) $(BUILD)/socket_can.o $(BUILD)/debug_trace.o $(BUILD)/node_main.o $(BUILD)/bus_main.o $(BUILD)/check_main.o: | dirs

$(BUS): $(BUILD)/bus_main.o
	$(CXX) $(CXXFLAGS) -o $@ $^

$(NODE): $(SMCP_OBJS) $(BUILD)/socket_can.o $(BUILD)/debug_trace.o $(BUILD)/node_main.o
	$(CXX) $(CXXFLAGS) -o $@ $^ -lreadline

$(CHECK): $(SMCP_OBJS) $(BUILD)/check_main.o
	$(CXX) $(CXXFLAGS) -o $@ $^

check: $(CHECK) base-check
	$(CHECK)

pool-check mem-check:
	$(MAKE) -C $(MEM_TEST) $@

job-check wire-check transport-check layers-check:
	$(MAKE) -C $(COMM_TEST) $@

FRAME_CHECK := $(BUILD)/frame_bitsery_check
SER_HDRS := \
	$(EMBEDDED)/libs/bitsery/custom/msb_bitpack.hpp \
	$(EMBEDDED)/libs/bitsery/custom/serializer.hpp \
	$(EMBEDDED)/libs/bitsery/custom/extensions.hpp
PROTO_HDRS := \
	$(ROOT)/src/smcp/new_smcp/proto/can.hpp \
	$(ROOT)/src/smcp/new_smcp/proto/name.hpp \
	$(ROOT)/src/smcp/new_smcp/proto/base/header.hpp \
	$(ROOT)/src/smcp/new_smcp/proto/ncp/header.hpp \
	$(ROOT)/src/smcp/new_smcp/proto/arp/header.hpp \
	$(ROOT)/src/smcp/new_smcp/proto/fault/header.hpp \
	$(ROOT)/src/smcp/new_smcp/proto/hb/pdu.hpp \
	$(ROOT)/src/smcp/new_smcp/proto/msg/header.hpp \
	$(ROOT)/src/smcp/new_smcp/proto/msg/pdu.hpp

$(FRAME_CHECK): frame_bitsery_check.cpp $(SER_HDRS) $(PROTO_HDRS) | dirs
	$(CXX) $(CXXFLAGS) -Werror -fno-exceptions -fno-rtti -o $@ frame_bitsery_check.cpp

frame-check: $(FRAME_CHECK)
	$(FRAME_CHECK)
	$(CXX) $(CXXFLAGS) -O2 -DNDEBUG -Werror -fno-exceptions -fno-rtti -o $(BUILD)/frame_bitsery_check_rel frame_bitsery_check.cpp
	$(BUILD)/frame_bitsery_check_rel
	$(CXX) $(CXXFLAGS) -Werror -fno-exceptions -fno-rtti -fsanitize=address,undefined -fno-omit-frame-pointer -o $(BUILD)/frame_bitsery_check_san frame_bitsery_check.cpp
	$(BUILD)/frame_bitsery_check_san

msb-check:
	$(MAKE) -C $(EMBEDDED)/libs/bitsery/test check

PROTO_CHECK := $(BUILD)/proto_check
PROTO_IMPL := $(BASE_IMPL) \
	$(ROOT)/src/smcp/new_smcp/node.hpp \
	$(wildcard $(ROOT)/src/smcp/new_smcp/proto/arp/*.hpp) \
	$(wildcard $(ROOT)/src/smcp/new_smcp/proto/hb/*.hpp)

$(PROTO_CHECK): proto_check.cpp $(SER_HDRS) $(PROTO_HDRS) $(PROTO_IMPL) | dirs
	$(CXX) $(CXXFLAGS) -Werror -fno-exceptions -fno-rtti -I$(COMM_TEST) -o $@ proto_check.cpp

proto-check: $(PROTO_CHECK)
	$(PROTO_CHECK)
	$(CXX) $(CXXFLAGS) -O2 -DNDEBUG -Werror -fno-exceptions -fno-rtti -I$(COMM_TEST) -o $(BUILD)/proto_check_rel proto_check.cpp
	$(BUILD)/proto_check_rel
	$(CXX) $(CXXFLAGS) -Werror -fno-exceptions -fno-rtti -fsanitize=address,undefined -fno-omit-frame-pointer -I$(COMM_TEST) -o $(BUILD)/proto_check_san proto_check.cpp
	$(BUILD)/proto_check_san

BASE_CHECK := $(BUILD)/base_check
BASE_IMPL := \
	$(ROOT)/src/smcp/new_smcp/proto/base/protocol.hpp \
	$(ROOT)/src/smcp/new_smcp/proto/base/service.hpp \
	$(EMBEDDED)/libs/comm/proto.hpp \
	$(EMBEDDED)/libs/comm/tx_slot.hpp \
	$(EMBEDDED)/libs/comm/transport.hpp \
	$(EMBEDDED)/libs/comm/tx_channel.hpp \
	$(EMBEDDED)/libs/comm/contract.hpp \
	$(EMBEDDED)/libs/comm/frame.hpp \
	$(COMM_TEST)/mock_transport.hpp

$(BASE_CHECK): base_check.cpp $(SER_HDRS) $(PROTO_HDRS) $(BASE_IMPL) | dirs
	$(CXX) $(CXXFLAGS) -Werror -fno-exceptions -fno-rtti -I$(COMM_TEST) -o $@ base_check.cpp

base-check: $(BASE_CHECK)
	$(BASE_CHECK)
	$(CXX) $(CXXFLAGS) -O2 -DNDEBUG -Werror -fno-exceptions -fno-rtti -I$(COMM_TEST) -o $(BUILD)/base_check_rel base_check.cpp
	$(BUILD)/base_check_rel
	$(CXX) $(CXXFLAGS) -Werror -fno-exceptions -fno-rtti -fsanitize=address,undefined -fno-omit-frame-pointer -I$(COMM_TEST) -o $(BUILD)/base_check_san base_check.cpp
	$(BUILD)/base_check_san

ARP_CHECK := $(BUILD)/arp_check
ARP_IMPL := $(BASE_IMPL) $(wildcard $(ROOT)/src/smcp/new_smcp/proto/arp/*.hpp) \
	$(EMBEDDED)/libs/comm/job.hpp $(EMBEDDED)/libs/comm/timed_job.hpp

$(ARP_CHECK): arp_check.cpp $(SER_HDRS) $(PROTO_HDRS) $(ARP_IMPL) | dirs
	$(CXX) $(CXXFLAGS) -Werror -fno-exceptions -fno-rtti -I$(COMM_TEST) -o $@ arp_check.cpp

arp-check: $(ARP_CHECK)
	$(ARP_CHECK)
	$(CXX) $(CXXFLAGS) -O2 -DNDEBUG -Werror -fno-exceptions -fno-rtti -I$(COMM_TEST) -o $(BUILD)/arp_check_rel arp_check.cpp
	$(BUILD)/arp_check_rel
	$(CXX) $(CXXFLAGS) -Werror -fno-exceptions -fno-rtti -fsanitize=address,undefined -fno-omit-frame-pointer -I$(COMM_TEST) -o $(BUILD)/arp_check_san arp_check.cpp
	$(BUILD)/arp_check_san

HB_CHECK := $(BUILD)/hb_check
HB_IMPL := $(BASE_IMPL) $(wildcard $(ROOT)/src/smcp/new_smcp/proto/hb/*.hpp)

$(HB_CHECK): hb_check.cpp $(SER_HDRS) $(PROTO_HDRS) $(HB_IMPL) | dirs
	$(CXX) $(CXXFLAGS) -Werror -fno-exceptions -fno-rtti -I$(COMM_TEST) -o $@ hb_check.cpp

hb-check: $(HB_CHECK)
	$(HB_CHECK)
	$(CXX) $(CXXFLAGS) -O2 -DNDEBUG -Werror -fno-exceptions -fno-rtti -I$(COMM_TEST) -o $(BUILD)/hb_check_rel hb_check.cpp
	$(BUILD)/hb_check_rel
	$(CXX) $(CXXFLAGS) -Werror -fno-exceptions -fno-rtti -fsanitize=address,undefined -fno-omit-frame-pointer -I$(COMM_TEST) -o $(BUILD)/hb_check_san hb_check.cpp
	$(BUILD)/hb_check_san

SEGMENT_OBJS := \
	$(BUILD)/console.o \
	$(BUILD)/show_console.o \
	$(BUILD)/server.o \
	$(BUILD)/axis.o

$(SEGMENT): $(SMCP_OBJS) $(SEGMENT_OBJS) $(BUILD)/segment_check.o
	$(CXX) $(CXXFLAGS) -o $@ $^

segment-check: $(SEGMENT)
	$(SEGMENT)

$(BUILD)/ilink.o: $(SMCP_SRC)/ilink.cpp $(SMCP_SRC)/ilink.hpp $(SMCP_SRC)/message.hpp
	$(CXX) $(CXXFLAGS) -c -o $@ $<
$(BUILD)/can_link.o: $(SMCP_SRC)/can_link.cpp $(SMCP_SRC)/can_link.hpp $(SMCP_SRC)/ilink.hpp
	$(CXX) $(CXXFLAGS) -c -o $@ $<
$(BUILD)/message.o: $(SMCP_SRC)/message.cpp $(SMCP_SRC)/message.hpp
	$(CXX) $(CXXFLAGS) -c -o $@ $<
$(BUILD)/multi_byte.o: $(SMCP_SRC)/session/multi_byte.cpp $(SMCP_SRC)/session/multi_byte.hpp
	$(CXX) $(CXXFLAGS) -c -o $@ $<
$(BUILD)/node.o: $(SMCP_SRC)/node.cpp $(SMCP_SRC)/node.hpp $(SMCP_SRC)/session.hpp
	$(CXX) $(CXXFLAGS) -c -o $@ $<
$(BUILD)/session.o: $(SMCP_SRC)/session.cpp $(SMCP_SRC)/session.hpp $(SMCP_SRC)/node.hpp \
	$(SMCP_SRC)/session/link_hb.hpp $(SMCP_SRC)/session/reply_wnd.hpp $(SMCP_SRC)/session/tagged_ops.hpp
	$(CXX) $(CXXFLAGS) -c -o $@ $<
$(BUILD)/link_hb.o: $(SMCP_SRC)/session/link_hb.cpp $(SMCP_SRC)/session/link_hb.hpp $(SMCP_SRC)/session.hpp
	$(CXX) $(CXXFLAGS) -c -o $@ $<
$(BUILD)/reply_wnd.o: $(SMCP_SRC)/session/reply_wnd.cpp $(SMCP_SRC)/session/reply_wnd.hpp $(SMCP_SRC)/session.hpp
	$(CXX) $(CXXFLAGS) -c -o $@ $<
$(BUILD)/tagged_ops.o: $(SMCP_SRC)/session/tagged_ops.cpp $(SMCP_SRC)/session/tagged_ops.hpp $(SMCP_SRC)/session.hpp
	$(CXX) $(CXXFLAGS) -c -o $@ $<
$(BUILD)/debug.o: $(SMCP_SRC)/debug.cpp $(SMCP_SRC)/debug.hpp
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(BUILD)/socket_can.o: socket_can.cpp socket_can.hpp
	$(CXX) $(CXXFLAGS) -c -o $@ $<
$(BUILD)/bus_main.o: bus_main.cpp wire_frame.hpp
	$(CXX) $(CXXFLAGS) -c -o $@ $<
$(BUILD)/debug_trace.o: debug_trace.cpp nack_fmt.hpp
	$(CXX) $(CXXFLAGS) -c -o $@ $<
$(BUILD)/node_main.o: node_main.cpp sim_node.hpp socket_can.hpp clock.hpp error_log.hpp nack_fmt.hpp
	$(CXX) $(CXXFLAGS) -c -o $@ $<
$(BUILD)/check_main.o: $(SMCP_TEST)/check_main.cpp sim_node.hpp hub_can.hpp error_log.hpp nack_fmt.hpp
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(BUILD)/console.o: $(SEG_SRC)/console.cpp $(SEG_SRC)/console.hpp | dirs
	$(CXX) $(CXXFLAGS) -c -o $@ $<
$(BUILD)/show_console.o: $(PUMS_SMCP)/show/console.cpp \
	$(PUMS_SMCP)/show/console.hpp $(SEG_SRC)/console.hpp | dirs
	$(CXX) $(CXXFLAGS) -c -o $@ $<
$(BUILD)/server.o: $(SEG_SRC)/server.cpp $(SEG_SRC)/server.hpp $(SEG_SRC)/message.hpp | dirs
	$(CXX) $(CXXFLAGS) -c -o $@ $<
$(BUILD)/axis.o: $(SEG_SRC)/axis.cpp $(SEG_SRC)/axis.hpp | dirs
	$(CXX) $(CXXFLAGS) -c -o $@ $<
$(BUILD)/segment_check.o: $(SMCP_TEST)/segment_check.cpp hub_can.hpp \
	$(PUMS_SMCP)/show/console.hpp $(SEG_SRC)/server.hpp | dirs
	$(CXX) $(CXXFLAGS) -c -o $@ $<

clean:
	rm -rf $(BUILD)

.PHONY: network-check
NETWORK_FLAGS := -Werror -fno-exceptions -fno-rtti -I$(COMM_TEST)
network-check: | dirs
	$(CXX) $(CXXFLAGS) $(NETWORK_FLAGS) network_check.cpp -o $(BUILD)/network_check
	$(BUILD)/network_check
	$(CXX) $(CXXFLAGS) $(NETWORK_FLAGS) -O2 -DNDEBUG network_check.cpp -o $(BUILD)/network_rel
	$(BUILD)/network_rel
	$(CXX) $(CXXFLAGS) $(NETWORK_FLAGS) -fsanitize=address,undefined -fno-omit-frame-pointer network_check.cpp -o $(BUILD)/network_san
	$(BUILD)/network_san

ARM_PREFIX ?= arm-none-eabi-
ARM_OPTIONS := -std=gnu++17 -mcpu=cortex-m4 -mthumb -Os -DNDEBUG -fstack-usage \
	-fno-rtti -fno-exceptions -I$(IFACES) -I$(EMBEDDED)/libs -I$(COMM_TEST) \
	-I$(EMBEDDED)/libs/bitsery/include -I$(ROOT)/src
.PHONY: arm-footprint
arm-footprint: | dirs
	$(ARM_PREFIX)g++ $(ARM_OPTIONS) -c arm_footprint.cpp -o $(BUILD)/stack.o
	$(ARM_PREFIX)size $(BUILD)/stack.o
	$(ARM_PREFIX)g++ $(ARM_OPTIONS) -DMEASURE_PRIVATE_LAYOUT -fno-access-control -c arm_footprint.cpp -o $(BUILD)/layout.o
	$(ARM_PREFIX)nm -S -t d $(BUILD)/layout.o | grep ' B '
