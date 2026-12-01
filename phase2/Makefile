CC=gcc
CXX=g++

CFLAGS=-Wall -Wextra -g
CXXFLAGS=-Wall -Wextra -g -std=c++17

LEX=flex
YACC=bison

EXE=al

all: $(EXE)

parser.c parser.h: parser.y
	$(YACC) -d -o parser.c parser.y

scanner.c: scanner.l parser.h
	$(LEX) -o scanner.c scanner.l

parser.o: parser.c
	$(CC) $(CFLAGS) -c parser.c -o parser.o

scanner.o: scanner.c
	$(CC) $(CFLAGS) -c scanner.c -o scanner.o

symtable.o: symtable.cpp symtable.h
	$(CXX) $(CXXFLAGS) -c symtable.cpp -o symtable.o

$(EXE): parser.o scanner.o symtable.o
	$(CXX) -DDEBUG=0 -o $(EXE) parser.o scanner.o symtable.o -lfl

clean:
	rm -f $(EXE) *.o parser.c parser.h scanner.c
