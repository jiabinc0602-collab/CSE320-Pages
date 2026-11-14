#include <assert.h>
#include <string.h>

#include "vm.h"

/* TODO return values are placeholders: NULL for no region, false for an
 * unavailable range, and SF_VM_INVALID_ADDRESS for an unsuccessful operation.
 * Implement the full contracts in vm.h, leaving outputs unchanged on failure.
 */

const sf_vm_region_t *sf_vm_find_region(const sf_vm_t *vm, sf_va_t va)
{
    // TODO: Return the reservation containing va, or NULL if none exists.
    
    for(int i = 0; i < vm->region_count; i++){
        sf_va_t start = vm->regions[i].start;
        size_t pages = vm->regions[i].pages;
        sf_va_t end = start + (sf_va_t)pages * SF_PAGE_SIZE;
        
        if (va >= start && va < end){
            return &vm->regions[i];
        }
    }
    return NULL;
}

bool sf_vm_range_available(sf_vm_t *vm, sf_va_t start, size_t pages)
{
    // TODO: Check range validity and overlap with reservations or present mappings.
    if (pages == 0 ||
    start < SF_USER_VA_BASE ||
    start >= SF_VA_LIMIT ||
    start % SF_PAGE_SIZE != 0) {
        // invalid start
        return false;
    }

    if (pages > (SF_VA_LIMIT - start) / SF_PAGE_SIZE) {
        // check if requested size is larger limit
        return false;
    }
    
    sf_va_t end = start + (sf_va_t)pages * SF_PAGE_SIZE;

    for(int i = 0; i < vm->region_count; i++){
        sf_va_t region_start = vm->regions[i].start;
        size_t region_pages = vm->regions[i].pages;
        sf_va_t region_end = region_start + (sf_va_t)region_pages * SF_PAGE_SIZE;
        
        if(start < region_end && end > region_start){
            return false;
        }
    }

    sf_va_t mapped_va;

    sf_vm_result_t result = sf_vm_next_mapped_page(
        vm, start, end, &mapped_va
    );

    if(result == SF_VM_PAGE_FAULT){
        // no mapping
        return true;
    }
    return false;
}

sf_vm_result_t sf_vm_alloc(
    sf_vm_t *vm, size_t pages, uint64_t permissions, sf_vm_region_t *out_region
)
{
    // TODO: Reserve the leftmost fitting range and assign a new allocation ID.
    // Do not allocate physical frames.
    (void)vm;
    (void)pages;
    (void)permissions;
    (void)out_region;
    return SF_VM_INVALID_ADDRESS;
}

sf_vm_result_t sf_vm_protect(
    sf_vm_t *vm, uint64_t allocation_id, uint64_t permissions
)
{
    // TODO: Update the reservation and its resident pages' permissions together.
    // Reject malformed resident entries before making changes.
    (void)vm;
    (void)allocation_id;
    (void)permissions;
    return SF_VM_INVALID_ADDRESS;
}

sf_vm_result_t sf_vm_free(sf_vm_t *vm, uint64_t allocation_id)
{
    // TODO: Free a reservation by ID, including resident data and empty tables.
    // Visit resident mappings without scanning every reserved virtual page.
    (void)vm;
    (void)allocation_id;
    return SF_VM_INVALID_ADDRESS;
}
