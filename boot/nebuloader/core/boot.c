#include <efi.h>
#include <efilib.h>
//#include <string.h>

#include "nbt.h"
#include "nbm.h"

#define STACK_ADDR              0x300000
#define STACK_PAGES             16
#define MAX_MEMORY_MAP_SIZE     (1024 * 16)



EFI_GUID gEfiAcpi20TableGuid =
{
    0x8868e871,
    0xe4f1,
    0x11d3,
    {
        0xbc,
        0x22,
        0x00,
        0x80,
        0xc7,
        0x3c,
        0x88,
        0x81
    }
};



static UINT8
memory_map_buffer[
    MAX_MEMORY_MAP_SIZE
];



EFI_STATUS EFIAPI
efi_main(
    EFI_HANDLE ImageHandle,
    EFI_SYSTEM_TABLE *SystemTable
)
{
    InitializeLib(
        ImageHandle,
        SystemTable
    );



    EFI_STATUS Status;



    EFI_LOADED_IMAGE
        *LoadedImage = NULL;



    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL
        *FileSystem = NULL;



    EFI_FILE_PROTOCOL
        *Root = NULL;



    EFI_FILE_PROTOCOL
        *File = NULL;



    NBT_HANDLE
        Table;



    VOID
        *TableBuffer = NULL;



    Print(
        L"[Nebulon] Boot Start\n"
    );



    /*
     * Obtain loaded image
     */

    Status =
        uefi_call_wrapper(
            BS->HandleProtocol,
            3,
            ImageHandle,
            &gEfiLoadedImageProtocolGuid,
            (VOID **)&LoadedImage
        );

    Print(
        L"LoadedImage %r\n",
        Status
    );

    if(EFI_ERROR(Status))
    {
        return Status;
    }



    /*
     * Locate filesystem
     */

    Status =
        uefi_call_wrapper(
            BS->HandleProtocol,
            3,
            LoadedImage->DeviceHandle,
            &gEfiSimpleFileSystemProtocolGuid,
            (VOID **)&FileSystem
        );

    Print(
        L"FileSystem %r\n",
        Status
    );

    if(EFI_ERROR(Status))
    {
        return Status;
    }



    /*
     * Open EFI volume
     */

    Status =
        uefi_call_wrapper(
            FileSystem->OpenVolume,
            2,
            FileSystem,
            &Root
        );

    Print(
        L"OpenVolume %r\n",
        Status
    );

    if(EFI_ERROR(Status))
    {
        return Status;
    }



    /*
     * Open boot table
     */

    Status =
        uefi_call_wrapper(
            Root->Open,
            5,
            Root,
            &File,
            L"\\EFI\\NEBULON\\nebulon.nbt",
            EFI_FILE_MODE_READ,
            0
        );

    Print(
        L"Open %r\n",
        Status
    );

    if(EFI_ERROR(Status))
    {
        return Status;
    }



    Print(
        L"NBT File Opened\n"
    );

    /*
     * Load and validate
     * Nebulon Boot Table
     */

    Status =
        NbtOpenFromFile(
            File,
            &Table,
            &TableBuffer
        );

    if(EFI_ERROR(Status))
    {
        Print(
            L"Failed to load NBT (%r)\n",
            Status
        );

        uefi_call_wrapper(
            File->Close,
            1,
            File
        );

        return Status;
    }



    Print(
        L"NBT Loaded Successfully\n"
    );



    Print(
        L"Boot Entries : %u\n",
        Table.table->header.entry_count
    );



    /*
     * Temporary:
     * Boot first entry.
     *
     * Later this becomes
     * the Boot Policy
     * Manager.
     */

    if(Table.table->header.entry_count == 0)
    {
        Print(
            L"No boot entries found.\n"
        );

        FreePool(
            TableBuffer
        );

        uefi_call_wrapper(
            File->Close,
            1,
            File
        );

        return EFI_NOT_FOUND;
    }



    NBT_ENTRY *Entry = NULL;
    
    for(uint32_t i = 0;
        i < Table.table->header.entry_count;
        i++)
    {
        NBT_ENTRY *Current =
            &Table.table->entries[i];
    
        if((Current->flags & NBT_ENTRY_ACTIVE) &&
           (Current->flags & NBT_ENTRY_DEFAULT))
        {
            Entry = Current;
            break;
        }
    }

    if(Entry == NULL)
    {
        Print(
            L"No active default boot entry found.\n"
        );

        FreePool(
            TableBuffer
        );

        uefi_call_wrapper(
            File->Close,
            1,
            File
        );

        return EFI_NOT_FOUND;
    }

    Print(L"\n");
    Print(L"Selected Boot Entry\n");
    Print(L"-------------------\n");
    
    Print(
        L"Name : %a\n",
        Entry->name
    );
    
    Print(
        L"NBM  : %a\n",
        Entry->nbm_path
    );
    
    Print(
        L"Flags: 0x%08x\n",
        Entry->flags
    );



    /*
     * STEP 2.2
     *
     * Open the .nbm
     * specified by
     * Entry->nbm_path
     */
	/*
	 * =====================================================
	 * Load NBM module
	 * =====================================================
	 */

	
	NBM_HANDLE *Module;
	
	Module = AllocateZeroPool(sizeof(NBM_HANDLE));
	
	if(Module == NULL)
	{
	    return EFI_OUT_OF_RESOURCES;
	}
	
	Status =
	    NbmLoadModule(
	        Root,
	        (CHAR8 *)Entry->nbm_path,
	        Module
	    );
	
	if(EFI_ERROR(Status))
	{
	    Print(
	        L"Failed to load NBM (%r)\n",
	        Status
	    );
	
	    FreePool(
	        TableBuffer
	    );
	
	    return Status;
	}
	
	Print(
	    L"NBM loaded successfully.\n"
	);
	
	
	
	/*
	 * =====================================================
	 * Build execution context
	 * =====================================================
	 */
	
	NBM_CONTEXT *Context;
	
	Context =
	    AllocateZeroPool(
	        sizeof(NBM_CONTEXT)
	    );
	
	if(Context == NULL)
	{
	    return EFI_OUT_OF_RESOURCES;
	}
	
	Context->ImageHandle =
	    ImageHandle;
	
	Context->SystemTable =
	    SystemTable;
	
	
	
	/*
	 * =====================================================
	 * Execute module
	 * =====================================================
	 */
	
	Status =
	    NbmExecuteModule(
	        Module,
	        Context
	    );
	
	if(EFI_ERROR(Status))
	{
	    Print(
	        L"NBM execution failed (%r)\n",
	        Status
	    );
	
	    NbmUnloadModule(
	        Module
	    );
	
	    FreePool(
	        TableBuffer
	    );
	
	    return Status;
	}
	
	
	
	/*
	 * =====================================================
	 * Cleanup
	 * =====================================================
	 */
	
	Status =
	    NbmUnloadModule(
	        Module
	    );
	
	if(EFI_ERROR(Status))
	{
	    Print(
	        L"Warning: Failed to unload NBM (%r)\n",
	        Status
	    );
	}
	
	FreePool(
	    TableBuffer
	);
	
	Print(
	    L"\nNebulon boot completed.\n"
	);
	
    
    Print(
        L"NBM loaded successfully.\n"
    );


    Print(
        L"\nNebuloader Idle\n"
    );



    while(1)
    {
        __asm__ __volatile__("hlt");
    }



    return EFI_SUCCESS;
}
