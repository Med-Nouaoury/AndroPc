/* Lets a library write itself into the Windows registry. Wine's regsvr32 cannot open libraries for x64 programs. */

#include <stdarg.h>

#include "windef.h"
#include "winbase.h"
#include "winnls.h"
#include "objbase.h"

static void say( const WCHAR *text )
{
    HANDLE out = GetStdHandle( STD_OUTPUT_HANDLE );
    char line[300];
    DWORD count = WideCharToMultiByte( CP_UTF8, 0, text, -1, line, sizeof(line), NULL, NULL );

    if (count) WriteFile( out, line, count - 1, &count, NULL );
}

/* The one argument is the name of the library. */
void start(void)
{
    const WCHAR *name = GetCommandLineW(), *end;
    HRESULT (WINAPI *add)(void);
    HMODULE library;
    UINT error = 1;

    /* Neither the program's name nor the library's contains a space, see Windows.kt. */
    for (end = name; *end; end++) if (*end == ' ') name = end + 1;
    say( name );
    /* Libraries that Wine's own tool adds may expect this. */
    CoInitialize( NULL );
    if (!(library = LoadLibraryW( name ))) say( L": not found\n" );
    else if (!(add = (void *)GetProcAddress( library, "DllRegisterServer" )) || add() < 0) say( L": failed\n" );
    else
    {
        say( L": added\nresult=ok\n" );
        error = 0;
    }
    ExitProcess( error );
}
