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
    
    for(size_t i = 0; i < vm->region_count; i++){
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

    for(size_t i = 0; i < vm->region_count; i++){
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
    if (pages > (SF_VA_LIMIT - SF_USER_VA_BASE) / SF_PAGE_SIZE || pages == 0) {
        // check if requested size is larger limit
        return SF_VM_INVALID_ADDRESS;
    } else if(!sf_permissions_valid(permissions)){
        // checks valid permissions
        return SF_VM_PROTECTION_FAULT;
    } else if((vm->region_count >= SF_VM_MAX_REGIONS) || 
            (vm->next_allocation_id > INT64_MAX)){
        return SF_VM_OUT_OF_MEMORY;
    }

    // range of starting and end address
    sf_va_t candidate = SF_USER_VA_BASE;
    sf_va_t requested_size = (sf_va_t)pages * SF_PAGE_SIZE;

    sf_va_t va;
    
    while(candidate <= SF_VA_LIMIT - requested_size) {
        sf_va_t end = candidate + requested_size;
        bool overlap = false;
        
        for(size_t i = 0; i < vm->region_count; i++){
            sf_va_t region_start = vm->regions[i].start;
            size_t region_pages = vm->regions[i].pages;
            sf_va_t region_end = region_start + (sf_va_t)region_pages * SF_PAGE_SIZE;

            //reservation overlap
            if(candidate < region_end && end > region_start){
                candidate = region_end;
                overlap = true;
                break;
            }
        }

        if(overlap){
            continue;
        }

        sf_vm_result_t result = sf_vm_next_mapped_page(vm, candidate, end, &va);
        
        // mapping check
        if(result == SF_VM_INVALID_ADDRESS){
            return result;
        } else if(result == SF_VM_PAGE_FAULT){
            sf_vm_region_t new_region;
            new_region.pages = pages;
            new_region.start = candidate;
            new_region.permissions = permissions;
            new_region.id = vm->next_allocation_id;
            
            // sorting the region addresses
            size_t insert_index = 0;

            while (insert_index < vm->region_count &&
                   vm->regions[insert_index].start < candidate) {
                insert_index++;
            }

            for (size_t k = vm->region_count; k > insert_index; k--) {
                vm->regions[k] = vm->regions[k - 1];
            }

            vm->regions[insert_index] = new_region;
            vm->region_count++;
            vm->next_allocation_id++;
            *out_region = new_region;
            return SF_VM_OK;
        }
        candidate = va + SF_PAGE_SIZE;
    }
    return SF_VM_OUT_OF_MEMORY;
}

sf_vm_result_t sf_vm_protect(
    sf_vm_t *vm, uint64_t allocation_id, uint64_t permissions
)
{
    // TODO: Update the reservation and its resident pages' permissions together.
    // Reject malformed resident entries before making changes.
    bool matching_region = false;
    uint64_t region_idx;

    for(size_t i = 0; i < vm->region_count; i++){
        if(vm->regions[i].id == allocation_id){
            region_idx = i;
            matching_region = true;
            break;
        }
    }
    if(!matching_region){
        return SF_VM_INVALID_ADDRESS;
    }

    // validating perms
    bool perm_valid = sf_permissions_valid(permissions);

    if(!perm_valid){
        return SF_VM_PROTECTION_FAULT;
    }


    // inspect mappings
    sf_vm_region_t *region = &vm->regions[region_idx];

    sf_va_t start = region->start;
    sf_va_t end = start + (sf_va_t)region->pages * SF_PAGE_SIZE;

    sf_va_t mapped_va;

    while(start < end){
        sf_vm_result_t result = sf_vm_next_mapped_page(vm, start, end, &mapped_va);

        // mapping check
        if(result == SF_VM_PAGE_FAULT){
            break;
        } else if(result != SF_VM_OK){
            return result;
        }

        sf_frame_t frame;
        uint64_t old_permissions;
        sf_vm_result_t page_result = sf_vm_lookup_page(vm, mapped_va, &frame, &old_permissions);
        
        if(page_result != SF_VM_OK){
            return page_result;
        }

        start = mapped_va + SF_PAGE_SIZE;
    }

    sf_va_t current = region->start;

    while(current < end){
        sf_vm_result_t result = sf_vm_next_mapped_page(vm, current, end, &mapped_va);

        if(result == SF_VM_PAGE_FAULT){
            break;
        } else if(result != SF_VM_OK){
            return result;
        }

        sf_vm_result_t protect_result = sf_vm_protect_page(vm, mapped_va, permissions);
        
        if(protect_result != SF_VM_OK){
            return protect_result;
        }
        current = mapped_va + SF_PAGE_SIZE;
    }

    region->permissions = permissions;
    return SF_VM_OK;
}

sf_vm_result_t sf_vm_free(sf_vm_t *vm, uint64_t allocation_id)
{
    // TODO: Free a reservation by ID, including resident data and empty tables.
    // Visit resident mappings without scanning every reserved virtual page.
    bool matching_region = false;
    uint64_t region_idx;
    for(size_t i = 0; i < vm->region_count; i++){
        if(vm->regions[i].id == allocation_id){
            matching_region = true;
            region_idx = i;
            break;
        }
    }
    if(!matching_region){
        return SF_VM_INVALID_ADDRESS;
    }

    // inspect mappings
    sf_vm_region_t *region = &vm->regions[region_idx];

    sf_va_t start = region->start;
    sf_va_t end = start + (sf_va_t)region->pages * SF_PAGE_SIZE;

    sf_va_t mapped_va;

    bool seen_frames[SF_NUM_FRAME] = {false};

    while(start < end){
        sf_vm_result_t result = sf_vm_next_mapped_page(vm, start, end, &mapped_va);

        // mapping check
        if(result == SF_VM_PAGE_FAULT){
            break;
        } else if(result != SF_VM_OK){
            return result;
        }

        sf_frame_t frame;
        uint64_t permissions;
        sf_vm_result_t page_result = sf_vm_lookup_page(vm, mapped_va, &frame, &permissions);
        
        if(page_result != SF_VM_OK){
            return page_result;
        }

        if(seen_frames[frame] == true){
            return SF_VM_INVALID_ADDRESS;
        }
        
        seen_frames[frame] = true;

        start = mapped_va + SF_PAGE_SIZE;
    }

    sf_va_t current = region->start;

    while(current < end){
        sf_vm_result_t result = sf_vm_next_mapped_page(vm, current, end, &mapped_va);

        sf_frame_t frame;

        if(result == SF_VM_PAGE_FAULT){
            break;
        } else if(result != SF_VM_OK){
            return result;
        }

        sf_vm_result_t unmap_result = sf_vm_unmap_page(vm, mapped_va, &frame);
        
        if(unmap_result != SF_VM_OK){
            return unmap_result;
        }
        sf_vm_result_t free_result = sf_frame_free(vm, frame);
        
        if(free_result != SF_VM_OK){
            return free_result;
        }

        current = mapped_va + SF_PAGE_SIZE;
    }
     // sorting the region addresses
    
    for (size_t k = region_idx; k+1 < vm->region_count; k++) {
        vm->regions[k] = vm->regions[k + 1];
    }
    vm->region_count--;
    return SF_VM_OK;
}
