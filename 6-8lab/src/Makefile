CXX = g++
CXXFLAGS = -std=c++17 -Wall -Wextra -O2 -pthread
LDLIBS = -l:libzmq.so.5

all: controller node
controller: controller.cpp common.h zmq_min.h
	$(CXX) $(CXXFLAGS) -o $@ controller.cpp $(LDLIBS)
node: node.cpp common.h zmq_min.h
	$(CXX) $(CXXFLAGS) -o $@ node.cpp $(LDLIBS)
clean:
	rm -f controller node
.PHONY: all clean
