CC=gcc
CXX=g++

CXXFLAGS=-Wall -Wextra -Wpedantic -Wshadow -g -std=c++17 -Iinclude

LEX=flex
YACC=bison

EXE=al
VM_EXE=avm

all: $(EXE) $(VM_EXE)

parser.cpp parser.h: parser.y
	$(YACC) -d -o parser.cpp parser.y

scanner.cpp: scanner.l parser.h
	$(LEX) -o scanner.cpp scanner.l

parser.o: parser.cpp
	$(CXX) $(CXXFLAGS) -c parser.cpp -o parser.o

scanner.o: scanner.cpp
	$(CXX) $(CXXFLAGS) -c scanner.cpp -o scanner.o

symtable.o: symtable.cpp symtable.h
	$(CXX) $(CXXFLAGS) -c symtable.cpp -o symtable.o

ir.o: ir.cpp include/ir.h
	$(CXX) $(CXXFLAGS) -c ir.cpp -o ir.o

target_codegen.o: target_codegen.cpp include/target_codegen.h include/vm_types.h include/ir.h symtable.h
	$(CXX) $(CXXFLAGS) -c target_codegen.cpp -o target_codegen.o

avm.o: avm.cpp include/avm.h include/vm_types.h
	$(CXX) $(CXXFLAGS) -c avm.cpp -o avm.o

avm_main.o: avm_main.cpp include/avm.h include/vm_types.h
	$(CXX) $(CXXFLAGS) -c avm_main.cpp -o avm_main.o

$(EXE): parser.o scanner.o symtable.o ir.o target_codegen.o
	$(CXX) $(CXXFLAGS) -o $(EXE) parser.o scanner.o symtable.o ir.o target_codegen.o

$(VM_EXE): avm.o avm_main.o
	$(CXX) $(CXXFLAGS) -o $(VM_EXE) avm.o avm_main.o

clean:
	rm -f $(EXE) $(VM_EXE) *.o parser.cpp parser.h scanner.cpp
