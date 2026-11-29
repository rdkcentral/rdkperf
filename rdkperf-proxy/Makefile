BUILD_DIR ?= $(PWD)/build

CXXFLAGS += -Wall -Wextra -Werror -fPIC -std=c++17
CPPFLAGS += -I$(PWD)
LDFLAGS += -ldl -lpthread -lstdc++

VERSIONED_NAME = librdkperf-proxy.so.1
NAME = librdkperf-proxy.so

SRC_DIRS = src
SRCS := $(shell find $(SRC_DIRS) -name '*.cpp' -o -name '*.c')
OBJS := $(SRCS:%=$(BUILD_DIR)/%.o)

all: $(BUILD_DIR)/$(VERSIONED_NAME) $(BUILD_DIR)/$(NAME)

$(BUILD_DIR)/%.c.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(CPPFLAGS) -c $< -o $@

$(BUILD_DIR)/%.cpp.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) -c $< -o $@

$(BUILD_DIR)/$(VERSIONED_NAME): $(OBJS)
	@mkdir -p $(dir $@)
	$(CXX) -shared -Wl,-soname,$(VERSIONED_NAME) -o $@ $(OBJS) $(LDFLAGS)

$(BUILD_DIR)/$(NAME): $(BUILD_DIR)/$(VERSIONED_NAME)
	ln -sf $(VERSIONED_NAME) $@

clean:
	rm -rf $(BUILD_DIR)
