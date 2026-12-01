%{

#if DEBUG
	#define DEBUG_PRINT(fmt, ...) fprintf(stderr, "DEBUG: " fmt "\n", ##__VA_ARGS__)
#else
	#define DEBUG_PRINT(fmt, ...) 
#endif



extern FILE *yyin, *yyout;
extern int yylineno;

struct alpha_token_t{
	unsigned int 	numline;
	unsigned int 	numToken;
	char*		content;
	char*		type;
	struct alpha_token_t* alpha_yylex;

	char* specific_type;
	char* extra;
};

#include <stdlib.h>
#include "tokens_macros.h"

void put_content_type(struct alpha_token_t* token,const char* content,const  char* type,const char* specific_type, const char* extra);
void process_escape_characters(char* str);

#define YY_DECL int alpha_yylex(void* yyval)

/*stack API for block comments*/
struct block_comment_node{
	
	int starting_line;
	struct block_comment_node* next;
};
struct block_comment_node* Top = NULL;
int push_block_comment(int starting_line);
int pop_block_comment(void);

%}


/*Flex options*/
%option noyywrap
%option yylineno
%x COMMENT INCLUDE
%x STRING

/*Flex macros*/

/*keywords*/
if		"if"
else		"else"
while 		"while"
for		"for"
function 	"function"
return		"return"
break		"break"
continue	"continue"
and		"and"
not		"not"
or		"or"
local		"local"
true		"true"
false		"false"
nil		"nil"

/*Operators*/
assignment	"="
add		"\+"
minus		"-"
mult		"\*"
divide		"/"
mod		"%"
equal		"=="
unequal		"!="
plus_plus	"\+\+"
minus_minus 	"--"
greater		">"
not_greater	"<"
greater_eq	">="
not_great_eq	"<="

/*punctuation*/
left_brace	"\{"
right_brace	"\}"
left_squar_bra	"\["
right_squar_bra	"\]"
left_pare	"\("
right_pare 	"\)"
semicolon 	";"
comma		","
colon		":"
double_colon	"::"
dot		"\."
double_dot	"\.\."

/*int and real number constants*/
int_constant	[0-9]+
real_constant	[0-9]+\.[0-9]+

illegal_id	"_"[a-zA-Z][a-zA-Z_0-9]*

/*identifiers*/
id		[a-zA-Z][a-zA-Z_0-9]*

/*escaped characters must be translated to relevant characters*/

string		\"([^\"\\]|\\.)*\"

line_comment 	"//"[^\n]*

ignore_spaces 	[ \t\n\r]+

%%

\"          { 
             BEGIN(STRING);
             //comment_start_line = yylineno;  
             yymore();
            }

<STRING>{
  \" {
    char* content = strdup(yytext);
    process_escape_characters(content);
    put_content_type((struct alpha_token_t*)yyval, content, "STRING", content, "char*");
    free(content);
    BEGIN(INITIAL);
    return 70;
  }
  
  \n {
    //yylineno++; //increase the lineno
    yymore();
  }
  
  \\\" {
    yymore();
  }
  
  \\. {
    yymore();  // Handle all other escape sequences
  }
  
  . {
    yymore();
  }
  
  <<EOF>> {
    fprintf(stderr, "Error: Unterminated string in line %d\n", yylineno/*comment_start_line*/);
    return 0;
  }
}


{line_comment}		{
			put_content_type((struct alpha_token_t*)yyval,"","COMMENT","LINE_COMMENT","enumerated");
			return LINE_COMMENT;}

"/*"            { 
			push_block_comment(yylineno);
			//comment_start_line = yylineno;
                     	BEGIN(COMMENT);

                 }  // Start of multiline comment
<COMMENT>"/*"		{
			DEBUG_PRINT("called push from COMMENT state");
			push_block_comment(yylineno);
			}
<COMMENT>"*/"       {	//this for a valid */ 
                        
			int comment_start  = pop_block_comment();

			//if pop fails cause of muliple */ */ */ */ */ ...
			if(comment_start == -1){
				fprintf(stderr,"Error: terminating comment that doesn't start at line %d\n",yylineno);

			}


			char line_info[100];
			//if we are not inside a comment
			if(Top == NULL){
				BEGIN(INITIAL);
				snprintf(line_info, sizeof(line_info), "Recognized block comment, line %d to %d",comment_start, yylineno);
			}else{
				snprintf(line_info, sizeof(line_info), "Recognized nested block comment, line %d to %d",comment_start, yylineno);
			}

			((struct alpha_token_t*)yyval)->numline = comment_start;
                        put_content_type((struct alpha_token_t*)yyval, line_info, "COMMENT", "BLOCK_COMMENT", "enumerated");
			
			return BLOCK_COMMENT; }

<COMMENT>[^/*]+       	{} /* skip everything that isn't / or * */
<COMMENT>[/*] 		{} /* skip any lone / or * */
<COMMENT><<EOF>>       {
			
			fprintf(stderr, "Error: Unterminated comment\n");
			return 0; }



{int_constant} 		{
			put_content_type((struct alpha_token_t*)yyval,yytext,"CONST_INT",yytext,"integer");
			return INT;}
{real_constant} 	{
			put_content_type((struct alpha_token_t*)yyval,yytext,"CONST_FLOAT",yytext,"float");
			return FLOAT;}


{if} 		{
		put_content_type((struct alpha_token_t*)yyval,yytext,"KEYWORD","IF","enumerated");
		return IF;}
{else} 		{
		put_content_type((struct alpha_token_t*)yyval,yytext,"KEYWORD","ELSE","enumerated");
		return ELSE;}
{while} 	{
		put_content_type((struct alpha_token_t*)yyval,yytext,"KEYWORD","WHILE","enumerated");
		return WHILE;}
{for} 		{
		put_content_type((struct alpha_token_t*)yyval,yytext,"KEYWORD","FOR","enumerated");
		return FOR;}
{function} 	{
		put_content_type((struct alpha_token_t*)yyval,yytext,"KEYWORD","FUNCTION","enumerated");
		return FUNCTION;}
{return} 	{
		put_content_type((struct alpha_token_t*)yyval,yytext,"KEYWORDS","RETURN","enumerated");
		return RETURN;}
{break} 	{
		put_content_type((struct alpha_token_t*)yyval,yytext,"KEYWORD","BREAK","enumerated");
		return BREAK;}
{continue} 	{
		put_content_type((struct alpha_token_t*)yyval,yytext,"KEYWORD","CONTINUE","enumerated");

		return CONTINUE;}
{and} 		{
		put_content_type((struct alpha_token_t*)yyval,yytext,"KEYWORD","AND","enumerated");
		return AND;}
{not} 		{
		put_content_type((struct alpha_token_t*)yyval,yytext,"KEYWORD","NOT","enumerated");
		return NOT;}
{or} 		{
		put_content_type((struct alpha_token_t*)yyval,yytext,"KEYWORD","OR","enumerated");
		return OR;}
{local} 	{
		put_content_type((struct alpha_token_t*)yyval,yytext,"KEYWORD","LOCAL","enumerated");
		return LOCAL;}
{true} 		{
		put_content_type((struct alpha_token_t*)yyval,yytext,"KEYWORD","TRUE","enumerated");
		return TRUE;}
{false} 	{
		put_content_type((struct alpha_token_t*)yyval,yytext,"KEYWORD","FALSE","enumerated");
		return FALSE;}
{nil}	 	{
		put_content_type((struct alpha_token_t*)yyval,yytext,"KEYWORD","NIL","enumerated");
		return NIL;}


{assignment} 	{
		put_content_type((struct alpha_token_t*)yyval,yytext,"OPERATOR","ASSIGNMENT","enumerated" );
		return '=';}
{add} 		{
		put_content_type((struct alpha_token_t*)yyval,yytext,"OPERATOR","PLUS","enumerated" );
		return '+';}
{minus} 	{
		put_content_type((struct alpha_token_t*)yyval,yytext,"OPERATOR","MINUS","enumerated" );
		return '-';}
{mult} 		{
		put_content_type((struct alpha_token_t*)yyval,yytext,"OPERATOR","ASTERISK","enumerated" );
		return '*';}
{divide} 	{
		put_content_type((struct alpha_token_t*)yyval,yytext,"OPERATOR","SLASH","enumerated" );
		return '/';}
{mod} 		{
		put_content_type((struct alpha_token_t*)yyval,yytext,"OPERATOR","PERCENT","enumerated" );
		return '%';}
{equal} 	{
		put_content_type((struct alpha_token_t*)yyval,yytext,"OPERATOR","EQUALITY","enumerated" );
		return EQUAL;}
{unequal} 	{
		put_content_type((struct alpha_token_t*)yyval,yytext,"OPERATOR","UNEQUALITY","enumerated" );
		return NOT_EQUAL;}
{plus_plus} 	{
		put_content_type((struct alpha_token_t*)yyval,yytext,"OPERATOR","PLUS PLUS","enumerated");
		return DOUBLE_PLUS;}
{minus_minus} 	{
		put_content_type((struct alpha_token_t*)yyval,yytext,"OPERATOR","MINUS MINUS","enumerated" );
		return DOUBLE_MINUS;}
{greater} 	{
		put_content_type((struct alpha_token_t*)yyval,yytext,"OPERATOR","GREATER THAN","enumerated" );
		return GREATER;}
{not_greater} 	{
		put_content_type((struct alpha_token_t*)yyval,yytext,"OPERATOR","LESS THAN","enumerated" );
		return LESS;}
{greater_eq} 	{
		put_content_type((struct alpha_token_t*)yyval,yytext,"OPERATOR","GREATER EQUAL","enumerated" );
		return GREATER_EQUAL;}
{not_great_eq} 	{
		put_content_type((struct alpha_token_t*)yyval,yytext,"OPERATOR","LESS THAN EQUAL","enumerated" );
		return LESS_EQUAL;}

{left_brace} 		{
			put_content_type((struct alpha_token_t*)yyval,yytext,"PUNCTUATION","LEFT_BRACE","enumerated" );
			return '{';}
{right_brace} 		{
			put_content_type((struct alpha_token_t*)yyval,yytext,"PUNCTUATION","RIGHT_BRACE","enumerated" );
			return '}';}
{left_squar_bra} 	{
			put_content_type((struct alpha_token_t*)yyval,yytext,"PUNCTUATION","RIGHT_SQUARE_BRACKER","enumerated" );
			return '[';}
{right_squar_bra} 	{
			put_content_type((struct alpha_token_t*)yyval,yytext,"PUNCTUATION","LEFT_SQUARE_BRACKET","enumerated" );
			return ']';}
{left_pare} 		{
			put_content_type((struct alpha_token_t*)yyval,yytext,"PUNCTUATION","LEFT_PARENTHESIS","enumerated" );
			return '(';}
{right_pare} 		{
			put_content_type((struct alpha_token_t*)yyval,yytext,"PUNCTUATION","RIGHT_PARENTHESIS","enumerated" );
			return ')';}
{semicolon} 		{
			put_content_type((struct alpha_token_t*)yyval,yytext,"PUNCTUATION","SEMICOLON","enumerated" );
			return ';';}
{comma} 		{
			put_content_type((struct alpha_token_t*)yyval,yytext,"PUNCTUATION","COMMA","enumerated" );
			return ',';}
{colon} 		{
			put_content_type((struct alpha_token_t*)yyval,yytext,"PUNCTUATION","COLON","enumerated" );
			return ':';}
{double_colon} 		{
			put_content_type((struct alpha_token_t*)yyval,yytext,"PUNCTUATION","COLON COLON","enumerated" );
			return DOUBLE_COLON;}
{dot}	 		{
			put_content_type((struct alpha_token_t*)yyval,yytext,"PUNCTUATION","DOT","enumerated" );
			return '.';}
{double_dot}	 	{
			put_content_type((struct alpha_token_t*)yyval,yytext,"PUNCTUATION","DOT DOT","enumerated" );
			return DOTS;}

{illegal_id}		{fprintf(stderr,"Illegal Id \'%s\' in line %d \n",yytext,yylineno);
			return 9;}
{id} 			{
			put_content_type((struct alpha_token_t*)yyval,yytext,"IDENT",yytext,"char*" );
			return ID;}
{ignore_spaces}		{
			return 9;}

.		 	{fprintf(stderr,"Undefined character \'%s\' in line %d \n",yytext,yylineno);return 8;}
%%

int main(int argc, char** argv) {
    if (argc < 2) {
        fprintf(stderr, "Using file for input %s <input file> [output file]\n", argv[0]);
        return 1;
    }

    // Open input file
    if (!(yyin = fopen(argv[1], "r"))) {
        fprintf(stderr, "Cannot read file: %s\n", argv[1]);
        return 1;
    }

    // Open output file if provided, otherwise use stdout
    FILE *output = (argc >= 3) ? fopen(argv[2], "w") : stdout;
    if (argc >= 3 && !output) {
        fprintf(stderr, "Cannot write to file: %s\n", argv[2]);
        fclose(yyin);
        return 1;
    }

    struct alpha_token_t* current = (struct alpha_token_t*)malloc(sizeof(struct alpha_token_t));
    struct alpha_token_t* list_head = current;

    current->numToken = 0;
    current->numline = 0;
    current->alpha_yylex = NULL;
    current->content = NULL;
    current->type = NULL;
    current->specific_type = NULL;
    current->extra = NULL;

    int return_value;
    unsigned int counter = 0;

	fprintf(output,"--------------- 	Errors/Warnings		 ---------------\n\n");

    while ((return_value = alpha_yylex(current)) != 0) {
        if (return_value == 8 || return_value == 9) {
            continue;
        }
        current->numToken = ++counter;
	/*don't overwrite initial line of block comments*/
	if(current->numline == 0){        
		current->numline = yylineno;
	}
        current->alpha_yylex = (struct alpha_token_t*)malloc(sizeof(struct alpha_token_t));
        current = current->alpha_yylex;

        current->numToken = 0;
        current->numline = 0;
        current->alpha_yylex = NULL;
        current->content = NULL;
        current->type = NULL;
        current->specific_type = NULL;
        current->extra = NULL;
    }

    fprintf(output, "\n----------------	Lexical Analysis	 ----------------\n\n");

    while (list_head->alpha_yylex != NULL) {
        if (strcmp("IDENT", list_head->type) == 0) {
            fprintf(output, "%d: #%d \"%s\" %s \"%s\" <-%s\n", list_head->numline, list_head->numToken, 
                    list_head->content, list_head->type, list_head->specific_type, list_head->extra);
            list_head = list_head->alpha_yylex;
            continue;
        }

        if (strcmp("STRING", list_head->type) == 0) {
            fprintf(output, "%d: #%d %s %s %s <-%s\n", list_head->numline, list_head->numToken, 
                    list_head->content, list_head->type, list_head->specific_type, list_head->extra);
            list_head = list_head->alpha_yylex;
            continue;
        }

        fprintf(output, "%d: #%d \"%s\" %s %s <-%s\n", list_head->numline, list_head->numToken, 
                list_head->content, list_head->type, list_head->specific_type, list_head->extra);

        list_head = list_head->alpha_yylex;
    }

    // Close files
    fclose(yyin);
    if (output != stdout) {
        fclose(output);
    }

    return 0;
}


void put_content_type(struct alpha_token_t* token,const char* content, const char* type,const char* specific_type, const char* extra){

	token->content = (char*)malloc((strlen(content)+1)*sizeof(char));
	strcpy(token->content,content);
	//printf("The token content is %s \n",token->content);

	token->type = (char*)malloc((strlen(content)+1)*sizeof(char));
	strcpy(token->type,type);
	//printf("The token type is %s \n",token->type);

	token->specific_type = (char*)malloc((strlen(specific_type)+1)*sizeof(char));
	strcpy(token->specific_type,specific_type);
	//printf("The token specific_type is %s \n",token->specific_type);

	token->extra = (char*)malloc((strlen(extra)+1)*sizeof(char));
	strcpy(token->extra,extra);
	//printf("The token extra is %s \n",token->extra);
}


void process_escape_characters(char* str) {
    if (!str) return;
    
    char* src = str;
    char* dst = str;
    int backslash = 0;
    
    while (*src) {
        if (!backslash && *src == '\\') {
            backslash = 1;
            src++;
            continue;
        }
        
        if (backslash) {
	    DEBUG_PRINT("Encountered escaped character \\%c at line %d\n",*src,yylineno);
            switch (*src) {
                case 'n':  *dst++ = '\n'; break;
                case 't':  *dst++ = '\t'; break;
                case '\\': *dst++ = '\\'; break;
                case '"':  *dst++ = '\"'; break;
                case '\'': *dst++ = '\''; break;
                case 'b':  *dst++ = '\b'; break;
                case 'r':  *dst++ = '\r'; break;
                case 'f':  *dst++ = '\f'; break;
                case 'a':  *dst++ = '\a'; break;
                case 'v':  *dst++ = '\v'; break;
		case ' ': *dst++ = ' '; break;
                case '\n': 
			*dst++ = '\\'; 
			*dst++ = '\n'; 
			break;
                default:
                    // Keep both characters for invalid escapes
		    fprintf(stderr, "Warning: Invalid escape character \\%c at line %d\n",*src,yylineno);
                    *dst++ = '\\';
                    *dst++ = *src;
                    break;
            }
            backslash = 0;
            src++;
        } else {
            *dst++ = *src++;
        }

    }
    *dst = '\0';
}

int push_block_comment(int starting_line){

	DEBUG_PRINT("push block comment was called in line %d",yylineno);

	struct block_comment_node* new_node = malloc(sizeof(struct block_comment_node));
	if(new_node == NULL){
		return 0;
	}

	new_node->starting_line = starting_line;
	new_node->next = Top;

	Top = new_node;
	return 1;
}

int pop_block_comment(void){

	DEBUG_PRINT("pop block comment was called in line %d",yylineno);
	
	if(Top == NULL){

		return -1;
	}

	struct block_comment_node* old_top = Top;
	Top = Top->next;

	int return_value = old_top->starting_line;
	free(old_top);
	return return_value;
}


