CC=gcc
CXX=g++

CXXFLAGS=-Wall -Wextra -g -std=c++17

LEX=flex
YACC=bison

EXE=al

all: $(EXE)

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

$(EXE): parser.o scanner.o symtable.o ir.o
	$(CXX) $(CXXFLAGS) -o $(EXE) parser.o scanner.o symtable.o ir.o

clean:
	rm -f $(EXE) *.o parser.cpp parser.h scanner.cpp
