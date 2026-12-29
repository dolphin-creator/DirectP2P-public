CXX ?= g++
HIPCC ?= hipcc
BUILD_DIR ?= build
KEEPER ?= 0
CPPFLAGS ?=
CXXFLAGS ?= -O2 -std=c++17 -Wall -Wextra
SRC := src
MOCK := $(BUILD_DIR)/test_dp2p_mock
LIFE := $(BUILD_DIR)/test_dp2p_link_lifecycle
KEEPER_TEST := $(BUILD_DIR)/test_dp2p_keeper
GPU_BINS := $(BUILD_DIR)/dp2p_e2e $(BUILD_DIR)/dp2p_partner $(BUILD_DIR)/pingpong_amd_z

ifeq ($(KEEPER),1)
CPPFLAGS += -DDP2P_KEEPER
CUDA_HOME ?= /usr/local/cuda
CUDA_CPPFLAGS := -I$(CUDA_HOME)/include
CUDA_LDFLAGS := -L$(CUDA_HOME)/lib64 -Wl,-rpath,$(CUDA_HOME)/lib64 -lcudart
else
CUDA_CPPFLAGS :=
CUDA_LDFLAGS :=
endif

.PHONY: all test gpu clean
all: test

test: $(MOCK) $(LIFE) $(KEEPER_TEST)
	$(MOCK)
	$(LIFE)
	$(KEEPER_TEST)

$(MOCK): $(SRC)/dp2p_ce.cpp $(SRC)/test_dp2p_ce_mock.cpp $(SRC)/dp2p_ce.hpp
	mkdir -p $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(SRC)/dp2p_ce.cpp $(SRC)/test_dp2p_ce_mock.cpp -o $@ -lpthread

$(LIFE): $(SRC)/dp2p_ce.cpp $(SRC)/dp2p_link.cpp $(SRC)/test_dp2p_link_lifecycle.cpp $(SRC)/dp2p_ce.hpp $(SRC)/dp2p_link.hpp
	mkdir -p $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(SRC)/dp2p_ce.cpp $(SRC)/dp2p_link.cpp $(SRC)/test_dp2p_link_lifecycle.cpp -o $@ -lpthread

$(KEEPER_TEST): $(SRC)/dp2p_ce.cpp $(SRC)/dp2p_link.cpp $(SRC)/test_dp2p_keeper.cpp $(SRC)/dp2p_ce.hpp $(SRC)/dp2p_link.hpp tests/fake_cuda/cuda_runtime.h
	mkdir -p $(BUILD_DIR)
	$(CXX) $(filter-out -DDP2P_KEEPER -lcuda,$(CPPFLAGS)) -DDP2P_KEEPER -Itests/fake_cuda $(CXXFLAGS) $(SRC)/dp2p_ce.cpp $(SRC)/dp2p_link.cpp $(SRC)/test_dp2p_keeper.cpp -o $@ -lpthread

gpu: $(GPU_BINS)

$(BUILD_DIR)/dp2p_e2e: $(SRC)/dp2p_ce.cpp $(SRC)/dp2p_link.cpp $(SRC)/dp2p_test_e2e.cpp $(SRC)/dp2p_ce.hpp $(SRC)/dp2p_link.hpp
	mkdir -p $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(CUDA_CPPFLAGS) $(SRC)/dp2p_ce.cpp $(SRC)/dp2p_link.cpp $(SRC)/dp2p_test_e2e.cpp -o $@ $(CUDA_LDFLAGS) -lpthread

$(BUILD_DIR)/dp2p_partner: $(SRC)/dp2p_partner.cpp
	mkdir -p $(BUILD_DIR)
	$(HIPCC) -O2 -std=c++17 $^ -o $@ -lpthread

$(BUILD_DIR)/pingpong_amd_z: $(SRC)/pingpong_amd_z.cpp
	mkdir -p $(BUILD_DIR)
	$(HIPCC) -O2 -std=c++17 $^ -o $@ -lpthread

clean:
	rm -rf $(BUILD_DIR)
