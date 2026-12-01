#
#	file:Makefile
#	@version: 7/12/2025 
#
#

#Variables
CC = gcc
CFLAGS = -Wall -g
LEX = flex
LEX_SRC = scanner.l
LEX_OUT = scanner.c

SRC = $(LEX_OUT)
# $(VAR:patter=replacement)
OBJ = $(SRC:.c=.o) 
EXE = al

#Default target (Builds everything)
all: $(EXE)

# Build executable

# Linking Rule
$(EXE): $(OBJ)
	$(CC) -o $(EXE) $(OBJ)
	@echo "Linking --> $(EXE)"

#Compiling Rule
%.o: %.c #	$@ : $<
	$(CC) $(CFLAGS) -DDEBUG=0 -c $< -o $@
	@echo "Compiling --> $@"

#Flexing Rule
$(LEX_OUT): $(LEX_SRC)
	$(LEX) --outfile=$(LEX_OUT) $(LEX_SRC)
	@echo "Flexing --> $(LEX_SRC) to $(LEX_OUT)"

#Clean Rule
clean: 
	rm -f $(EXE) $(OBJ) $(LEX_OUT)
	@echo "Cleaned all build files"
