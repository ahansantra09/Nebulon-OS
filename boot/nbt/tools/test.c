#include <stdio.h>


/*
 * Test declarations
 */

int test_parser(void);

int test_valid_header(void);

int test_invalid_magic(void);

int test_boot_entry(void);

int test_memory(void);

int test_writer(void);



typedef int (*TEST_FUNCTION)(void);



typedef struct
{

    const char *name;

    TEST_FUNCTION function;


} TEST_CASE;





int main(void)
{

    TEST_CASE tests[] =
    {

        {
            "Parser Test",
            test_parser
        },


        {
            "Valid Header Test",
            test_valid_header
        },


        {
            "Invalid Magic Test",
            test_invalid_magic
        },


        {
            "Entry Validation Test",
            test_boot_entry
        },


        {
            "Memory Test",
            test_memory
        },


        {
            "Writer Test",
            test_writer
        }

    };



    int total =
        sizeof(tests) /
        sizeof(TEST_CASE);



    int failed = 0;



    printf("\nNebulon NBT Test Suite\n");
    printf("======================\n\n");



    for(int i = 0;
        i < total;
        i++)
    {

        printf("[TEST] %s ... ",
            tests[i].name);



        if(tests[i].function() != 0)
        {
            printf("FAILED\n");
            failed++;
        }
        else
        {
            printf("PASSED\n");
        }

    }



    printf("\n");



    if(failed)
    {

        printf(
            "FAILED: %d/%d tests\n",
            failed,
            total
        );


        return 1;
    }



    printf(
        "ALL TESTS PASSED\n"
    );


    return 0;
}
