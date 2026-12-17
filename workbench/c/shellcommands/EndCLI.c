/*
    Copyright (C) 1995-2008, The AROS Development Team. All rights reserved.

    Desc: EndCLI CLI command
*/

/******************************************************************************


    NAME

        EndCLI

    SYNOPSIS

    LOCATION

        C:

    FUNCTION

        Exits a Shell/CLI.

    INPUTS

    RESULT

    NOTES

    EXAMPLE

    BUGS

    SEE ALSO

    INTERNALS

    HISTORY

******************************************************************************/


#include <proto/dos.h>
#include <dos/dos.h>
#include <dos/dosextens.h>

#include <aros/shcommands.h>

AROS_SH0(EndCLI, 41.3)
{
    AROS_SHCOMMAND_INIT

    struct CommandLineInterface *cli = Cli();


    if (cli)
    {
        struct FileHandle *fhin = BADDR(cli->cli_StandardInput);

        if (cli->cli_CurrentInput && cli->cli_CurrentInput != cli->cli_StandardInput) {
            Close(cli->cli_CurrentInput);
            cli->cli_CurrentInput = cli->cli_StandardInput;

            /* The script Execute made in T:, which the Shell deletes when a
             * script ends; after EndCLI it does not see that end */
            if (AROS_BSTR_strlen(cli->cli_CommandFile))
            {
                DeleteFile(AROS_BSTR_ADDR(cli->cli_CommandFile));
                AROS_BSTR_setstrlen(cli->cli_CommandFile, 0);
            }
        }

        cli->cli_Background = DOSTRUE;

        fhin->fh_End = 0; /* Simulate an EOF */

        if (cli->cli_Interactive)
            Printf("Task %ld ending\n", ((struct Process *)FindTask(NULL))->pr_TaskNum);
    }

    return RETURN_OK;

    AROS_SHCOMMAND_EXIT
}
