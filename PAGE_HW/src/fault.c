#include <assert.h>
#include <string.h>

#include "vm.h"

/* SF_VM_INVALID_ADDRESS is a TODO failure placeholder.
 * Implement the result and ownership guarantees documented in vm.h.
 */

sf_vm_result_t sf_vm_handle_page_fault(
    sf_vm_t *vm, sf_va_t va, sf_vm_access_t access
)
{
    // TODO: Make a permitted, reserved page resident with zero-filled data.
    // Release acquired frames if mapping fails; do not perform the guest access.
    // If allocating the data frame succeeds but mapping fails, who releases that frame?
    if(va >= SF_VA_LIMIT || va < SF_USER_VA_BASE){
        return SF_VM_INVALID_ADDRESS;
    }
    uint64_t access_request= sf_access_permission(access);
    if(access_request == 0){
        return SF_VM_INVALID_ADDRESS;
    }

    const sf_vm_region_t *region = sf_vm_find_region(vm, va);
    if(region == NULL){
        return SF_VM_INVALID_ADDRESS;
    }

    if((region->permissions & access_request) == 0){
        return SF_VM_PROTECTION_FAULT;
    }
    
    if(va % SF_PAGE_SIZE != 0){
        // ensuring page aligned
        va = va - (va % SF_PAGE_SIZE);
    }

    uint64_t permissions;
    sf_frame_t frame;
    
    sf_pa_t pa;
    sf_vm_result_t page_result = sf_vm_translate(vm, va, access, &pa);

    if(page_result != SF_VM_PAGE_FAULT){
        return page_result;
    }

    bool allocated = sf_frame_allocator_alloc(&vm->frames, &frame);

    if(!allocated){
        return SF_VM_OUT_OF_MEMORY;
    }

    memset(&vm->data[frame * SF_PAGE_SIZE], 0, SF_PAGE_SIZE);

    sf_vm_result_t map_result = sf_vm_map_page(vm, va, frame, region->permissions);

    if(map_result != SF_VM_OK){
        sf_frame_free(vm, frame);
        return map_result;
    }

    return SF_VM_OK;

}
