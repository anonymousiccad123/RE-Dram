# ONLY use this makefile if you do NOT have a cmake 3.0+ version

CC=gcc
CXX=g++

FMT_LIB_DIR=ext/fmt/include
INI_LIB_DIR=ext/headers
JSON_LIB_DIR=ext/headers
ARGS_LIB_DIR=ext/headers

INC=-Isrc/ -I$(FMT_LIB_DIR) -I$(INI_LIB_DIR) -I$(ARGS_LIB_DIR) -I$(JSON_LIB_DIR)
CXXFLAGS=-Wall -O3 -fPIC -std=c++11 $(INC) -DFMT_HEADER_ONLY=1

LIB_NAME=libdramsim3.so
EXE_NAME=dramsim3main.out

EXTRA_ENF_SRC=$(wildcard enforcer_rtec/F_*.c)
EXTRA_ADAPTER=enforcer_rtec/enforcer_adapter.cc \
	enforcer_rtec/bank_cmd_enf_controller.c \
	enforcer_rtec/rank_act_enf_controller.c \
	enforcer_rtec/rank_misc_enf_controller.c
SRCS = src/bankstate.cc src/channel_state.cc src/command_queue.cc src/common.cc \
	src/configuration.cc src/controller.cc src/dram_system.cc src/hmc.cc \
	src/memory_system.cc src/refresh.cc src/simple_stats.cc src/timing.cc \
	$(EXTRA_ENF_SRC) $(EXTRA_ADAPTER)

ifeq (,$(EXTRA_ENF_SRC))
$(warning easy-rte enforcer not generated; run easy-rte tools to create enforcer_rtec/F_bank_cmd_enf.c)
else
INC += -Ienforcer_rtec
CXXFLAGS += -DUSE_RTEC_ENF
endif

EXE_SRCS = src/cpu.cc src/main.cc

OBJECTS = $(addsuffix .o, $(basename $(SRCS)))
EXE_OBJS = $(addsuffix .o, $(basename $(EXE_SRCS)))
EXE_OBJS := $(EXE_OBJS) $(OBJECTS)


all: $(LIB_NAME) $(EXE_NAME)

$(EXE_NAME): $(EXE_OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $^

$(LIB_NAME): $(OBJECTS)
	$(CXX) -g -shared -Wl,-soname,$@ -o $@ $^

%.o : %.cc
	$(CXX)  $(CXXFLAGS) -o $@ -c $<

%.o : %.c
	$(CC) -fPIC -O2 -o $@ -c $<

clean:
	-rm -f $(EXE_OBJS) $(LIB_NAME) $(EXE_NAME)