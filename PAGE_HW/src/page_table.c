#include <assert.h>
#include <string.h>
#include "vm.h"

sf_vm_result_t sf_vm_walk(
    sf_vm_t *vm, sf_va_t va, bool allocate, sf_pa_t *out_pte_pa
)
{

    /* TODO: Locate the bottom-level PTE slot, optionally creating missing tables.
     * Preserve existing state and release acquired frames if the walk fails.
     * See vm.h and the README for validation and result guarantees.
     */
    if(va >= SF_VA_LIMIT || va < SF_USER_VA_BASE){
       return SF_VM_INVALID_ADDRESS;
    }

    // track frames in case of rollback
    sf_frame_t new_frames[3];
    size_t new_count = 0;
    sf_pa_t modified_ptes[2];
    sf_pte_t original_ptes[2];
    size_t modified_count = 0;
    bool created_root = false;

    sf_vm_result_t result = SF_VM_OK;

    // missing root
    if(vm->root_frame == SF_INVALID_FRAME){
       if(allocate == false){
           return SF_VM_PAGE_FAULT;
       } else {
           sf_frame_t frame;
           if(!sf_frame_allocator_alloc(&vm->frames, &frame)){
               return SF_VM_OUT_OF_MEMORY;
           }
           // zero out the new frame
           memset(vm->data + frame * SF_PAGE_SIZE, 0, SF_PAGE_SIZE);
           vm->root_frame = frame;
           created_root = true;
           new_frames[new_count++] = frame;
       }
    }
    // root frame validation
    if (vm->root_frame >= SF_NUM_FRAME || !sf_frame_allocator_is_allocated(&vm->frames, vm->root_frame)) {
        result = SF_VM_INVALID_ADDRESS;
        goto rollback;
    }

    sf_frame_t current_frame = vm->root_frame;
    for(int lvl = 2; lvl >= 1; lvl--){
        //pte offset
        sf_pa_t pte_pa = current_frame * SF_PAGE_SIZE + sf_va_vpn(va, lvl) * sizeof(sf_pte_t);

        // read pte
        sf_pte_t pte = sf_vm_read_pte(vm, pte_pa);

        if(sf_pte_is_present(pte)){
            sf_frame_t frame = sf_pte_frame(pte);
            
            // intermediate pte validation
            if(sf_pte_flags(pte) != SF_PTE_V){
                result = SF_VM_INVALID_ADDRESS;
                goto rollback;
            }

            // frame validation
            if((frame >= SF_NUM_FRAME) || (!sf_frame_allocator_is_allocated(&vm->frames, frame))){
                result = SF_VM_INVALID_ADDRESS;
                goto rollback;
            }

            // cycle check
            if (frame == vm->root_frame || frame == current_frame) {
                result = SF_VM_INVALID_ADDRESS;
                goto rollback;
            }
            current_frame = frame;
        } else {
            if(!allocate){
                result = SF_VM_PAGE_FAULT;
                goto rollback;
            }

            sf_frame_t frame;
            
            if(!sf_frame_allocator_alloc(&vm->frames, &frame)){
                result = SF_VM_OUT_OF_MEMORY;
                goto rollback;
            }

            // zero out the new frame
            memset(vm->data + frame * SF_PAGE_SIZE, 0, SF_PAGE_SIZE);
            
            sf_pte_t inter = sf_pte_make(frame, SF_PTE_V);

            modified_ptes[modified_count] = pte_pa;
            original_ptes[modified_count] = pte;
            modified_count++;

            sf_vm_write_pte(vm, pte_pa, inter);
            
            current_frame = frame;
            new_frames[new_count++] = frame;
        }
    }

    sf_pa_t addr = current_frame * SF_PAGE_SIZE + sf_va_vpn(va, 0) * sizeof(sf_pte_t);
    *out_pte_pa = addr;
    return SF_VM_OK;

    rollback:
        // Restore original PTE values
        for (size_t i = 0; i < modified_count; i++) {
            sf_vm_write_pte(vm, modified_ptes[i], original_ptes[i]);
        }

        // allocated frames
        for(size_t i = 0; i < new_count; i++){
            sf_frame_allocator_free(&vm->frames, new_frames[i]);
        }

        // root
        if(created_root) {
            vm->root_frame = SF_INVALID_FRAME;
        }

        return result;
}

sf_vm_result_t sf_vm_map_page(
    sf_vm_t *vm, sf_va_t va, sf_frame_t frame, uint64_t permissions
)
{
    // TODO: Map an aligned virtual page to an allocated frame with valid permissions.
    if((va % SF_PAGE_SIZE != 0) || (va >= SF_VA_LIMIT || va < SF_USER_VA_BASE)){
        // if va is not page aligned or out of range
        return SF_VM_INVALID_ADDRESS;
    } else if (!sf_frame_allocator_is_allocated(&vm->frames, frame)){
        // invalid physical frame
        return SF_VM_INVALID_ADDRESS;
    } else if(!sf_permissions_valid(permissions)){
        return SF_VM_PROTECTION_FAULT;
    }

    sf_pa_t pte_pa;
    sf_vm_result_t result = sf_vm_walk(vm, va, true, &pte_pa);

    if(result != SF_VM_OK){
        return result;
    }

    sf_pte_t pte = sf_vm_read_pte(vm, pte_pa);

    if(sf_pte_is_present(pte)){
        return SF_VM_ALREADY_MAPPED;
    }

    sf_pte_t new_pte = sf_pte_make(frame, permissions | SF_PTE_V);
    sf_vm_write_pte(vm, pte_pa, new_pte);
    
    return SF_VM_OK;
}


sf_vm_result_t sf_vm_lookup_page(
    sf_vm_t *vm, sf_va_t va, sf_frame_t *out_frame, uint64_t *out_permissions
)
{
    // TODO: Find a valid present leaf and return its frame and permissions.
    // Do not allocate, consult the TLB, or check a particular access kind.
    sf_pa_t pte_pa;
    sf_vm_result_t result = sf_vm_walk(vm, va, false, &pte_pa);

    if(result != SF_VM_OK){
        return result;
    }

    sf_pte_t pte = sf_vm_read_pte(vm, pte_pa);

    if(!sf_pte_is_present(pte)){
        return SF_VM_PAGE_FAULT;
    }

    uint64_t permissions = sf_pte_permissions(pte);
    sf_frame_t frame = sf_pte_frame(pte);
    uint64_t flags = sf_pte_flags(pte);
    uint64_t allowed_flags = SF_PTE_V | SF_PTE_PERMISSIONS;
    sf_frame_t level0_frame = pte_pa / SF_PAGE_SIZE;
    sf_frame_t root_frame = vm->root_frame;
    sf_pa_t root_pte_pa = sf_pte_address(vm->root_frame, sf_va_vpn(va, 2));
    sf_pte_t root_pte = sf_vm_read_pte(vm, root_pte_pa);
    sf_frame_t level1_frame = sf_pte_frame(root_pte);

    if(!sf_permissions_valid(permissions) || 
    !sf_frame_allocator_is_allocated(&vm->frames, frame) || 
    ((flags & ~allowed_flags) != 0)){
        return SF_VM_INVALID_ADDRESS;
    } else if(frame == root_frame || 
        frame == level1_frame || 
        frame == level0_frame){
        return SF_VM_INVALID_ADDRESS;
    }

    *out_frame = frame;
    *out_permissions = permissions;
    return SF_VM_OK;
}

sf_vm_result_t sf_vm_translate(
    sf_vm_t *vm, sf_va_t va, sf_vm_access_t access, sf_pa_t *out_pa
)
{
    uint64_t required = sf_access_permission(access);

    // TODO: Translate a virtual address and check the requested access permission.
    if(!required){
        return SF_VM_INVALID_ADDRESS;
    }

    sf_frame_t frame;
    uint64_t permissions;
    sf_vm_result_t result = sf_vm_lookup_page(vm, va, &frame, &permissions);

    if(result != SF_VM_OK){
        return result;
    }

    if((permissions & required) == 0){
        return SF_VM_PROTECTION_FAULT;
    }

    sf_pa_t addr = frame  * SF_PAGE_SIZE + sf_va_page_offset(va);

    *out_pa = addr;
    return SF_VM_OK;
}

sf_vm_result_t sf_vm_resolve(
    sf_vm_t *vm, sf_va_t va, sf_vm_access_t access, sf_pa_t *out_pa
)
{
    // TODO: Resolve through the TLB and page table; handle a page fault and retry.
    // Follow vm.h for permission checks, retry limits, and statistics.
    if(va >= SF_VA_LIMIT || va < SF_USER_VA_BASE){
        return SF_VM_INVALID_ADDRESS;
    }
    uint64_t access_request= sf_access_permission(access);
    if(access_request == 0){
        return SF_VM_INVALID_ADDRESS;
    }

    sf_frame_t frame;
    uint64_t permissions;
    
    sf_tlb_entry_t entry;
    bool tlb_lookup = sf_tlb_lookup(&vm->tlb, va, &entry);

    if(tlb_lookup == true){
        vm->stats.tlb_hits++;
        if((entry.permissions & access_request) == 0){
            return SF_VM_PROTECTION_FAULT;
        }

        *out_pa = (sf_pa_t)entry.frame * SF_PAGE_SIZE + sf_va_page_offset(va);
        return SF_VM_OK;
    } else{
        vm->stats.tlb_misses++;
        sf_vm_result_t lookup_result = sf_vm_lookup_page(vm, va, &frame, &permissions);
        if(lookup_result != SF_VM_OK && lookup_result != SF_VM_PAGE_FAULT){
            return lookup_result;
        } else if (lookup_result == SF_VM_PAGE_FAULT){
            vm->stats.page_faults++;
            sf_vm_result_t fault_result = sf_vm_handle_page_fault(vm, va, access);
            
            if(fault_result != SF_VM_OK){
                return fault_result;
            }
        
            lookup_result = sf_vm_lookup_page(vm, va, &frame, &permissions);

            if(lookup_result != SF_VM_OK){
                return lookup_result;
            }
        }
    }
    sf_tlb_insert(&vm->tlb, va, frame, permissions);

    if((permissions & access_request) == 0){
        return SF_VM_PROTECTION_FAULT;
    }

    *out_pa = (sf_pa_t)frame * SF_PAGE_SIZE + sf_va_page_offset(va);

    return SF_VM_OK;
}

sf_vm_result_t sf_vm_protect_page(sf_vm_t *vm, sf_va_t va, uint64_t permissions)
{
    // TODO: Change leaf permissions, preserve its frame and data, and invalidate its TLB entry.
    if((va % SF_PAGE_SIZE != 0) || (va >= SF_VA_LIMIT || va < SF_USER_VA_BASE)){
        // if va is not page aligned or out of range
        return SF_VM_INVALID_ADDRESS;
    } else if(!sf_permissions_valid(permissions)){
        return SF_VM_PROTECTION_FAULT;
    }

    sf_pa_t pte_pa;
    sf_vm_result_t result = sf_vm_walk(vm, va, false, &pte_pa);
    
    if(result != SF_VM_OK){
        return result;
    }
    sf_frame_t frame;
    uint64_t old_permissions;

    sf_vm_result_t vm_result = sf_vm_lookup_page(vm, va, &frame, &old_permissions);
    if(vm_result != SF_VM_OK){
        return vm_result;
    }

    sf_pte_t new_pte = sf_pte_make(frame, permissions | SF_PTE_V);

    sf_vm_write_pte(vm, pte_pa, new_pte);

    sf_tlb_invalidate(&vm->tlb, va);

    return SF_VM_OK;
}


sf_vm_result_t sf_vm_unmap_page(sf_vm_t *vm, sf_va_t va, sf_frame_t *out_frame)
{
    // TODO: Remove the leaf, invalidate its TLB entry, and reclaim empty tables.
    // Return the data frame to the caller still allocated.
    if((va % SF_PAGE_SIZE != 0) || (va >= SF_VA_LIMIT || va < SF_USER_VA_BASE)){
        // if va is not page aligned or out of range
        return SF_VM_INVALID_ADDRESS;
    }

    sf_pa_t pte_pa;
    sf_vm_result_t result = sf_vm_walk(vm, va, false, &pte_pa);
    
    if(result != SF_VM_OK){
        return result;
    }
    sf_frame_t frame;
    uint64_t old_permissions;

    sf_vm_result_t vm_result = sf_vm_lookup_page(vm, va, &frame, &old_permissions);
    if(vm_result != SF_VM_OK){
        return vm_result;
    
    }

    sf_vm_write_pte(vm, pte_pa, 0);

    sf_frame_t level0_frame = pte_pa / SF_PAGE_SIZE;
    sf_pa_t root_pte_pa = sf_pte_address(vm->root_frame, sf_va_vpn(va, 2));
    sf_pte_t root_pte = sf_vm_read_pte(vm, root_pte_pa);
    sf_frame_t level1_frame = sf_pte_frame(root_pte);
    sf_pa_t level1_pte_pa = sf_pte_address(level1_frame, sf_va_vpn(va, 1));

    // loop to check whether a table is empty
    bool empty = true;

    for(size_t i = 0; i < SF_PAGE_SIZE / sizeof(sf_pte_t); i++){
        sf_pa_t entry_pa = level0_frame * SF_PAGE_SIZE + i * sizeof(sf_pte_t);

        sf_pte_t entry = sf_vm_read_pte(vm, entry_pa);
        if (sf_pte_is_present(entry)) {
            empty = false;
            break;
        }
    }

    if (empty) {
        sf_vm_write_pte(vm, level1_pte_pa, 0);
        sf_frame_allocator_free(&vm->frames, level0_frame);

        bool level1_empty = true;

        for (size_t i = 0; i < SF_PT_ENTRIES; i++) {
            sf_pa_t entry_pa = sf_pte_address(level1_frame, i);
            sf_pte_t entry = sf_vm_read_pte(vm, entry_pa);

            if (sf_pte_is_present(entry)) {
                level1_empty = false;
                break;
            }
        }

        if (level1_empty) {
            sf_vm_write_pte(vm, root_pte_pa, 0);
            sf_frame_allocator_free(&vm->frames, level1_frame);

            // check empty root
            bool root_empty = true;

            for (size_t i = 0; i < SF_PT_ENTRIES; i++) {
                sf_pa_t entry_pa = sf_pte_address(vm->root_frame, i);
                sf_pte_t entry = sf_vm_read_pte(vm, entry_pa);

                if (sf_pte_is_present(entry)) {
                    root_empty = false;
                    break;
                }
            }

            if (root_empty) {
                sf_frame_allocator_free(&vm->frames, vm->root_frame);
                vm->root_frame = SF_INVALID_FRAME;
            }
        }
    }
    sf_tlb_invalidate(&vm->tlb, va);

    *out_frame = frame;    

    return SF_VM_OK;
}


sf_vm_result_t sf_vm_next_mapped_page(
    sf_vm_t *vm, sf_va_t start, sf_va_t end, sf_va_t *out_va
)
{
    // TODO: Find the lowest mapped page in [start, end), skipping absent branches.
    // range validation
    if (start < SF_USER_VA_BASE || end > SF_VA_LIMIT ||
    start > end ||
    start % SF_PAGE_SIZE != 0 ||
    end % SF_PAGE_SIZE != 0) {
        return SF_VM_INVALID_ADDRESS;
    }

    if (start == end) {
        return SF_VM_PAGE_FAULT;
    }
    
    if(vm->root_frame == SF_INVALID_FRAME){
        return SF_VM_PAGE_FAULT;
    } else if(vm->root_frame >= SF_NUM_FRAME || !sf_frame_allocator_is_allocated(&vm->frames, vm->root_frame)){
        return SF_VM_INVALID_ADDRESS;
    }

    sf_va_t va = start;

    while(va < end){
        sf_pa_t root_pte_pa = sf_pte_address(
            vm->root_frame, 
            sf_va_vpn(va, 2));
        sf_pte_t root_pte = sf_vm_read_pte(vm, root_pte_pa);
        
        if(!sf_pte_is_present(root_pte)) {
            sf_va_t span = sf_va_level_span(2);
            va = (va / span + 1) * span;
            continue;
        }

        sf_frame_t level1_frame = sf_pte_frame(root_pte);
        if(
            (sf_pte_flags(root_pte) != SF_PTE_V) ||
            (level1_frame >= SF_NUM_FRAME) ||
            (!sf_frame_allocator_is_allocated(&vm->frames, level1_frame)) ||
            (level1_frame == vm->root_frame)
            ){
                return SF_VM_INVALID_ADDRESS;
        }
        sf_pa_t level1_pte_pa = sf_pte_address(level1_frame, sf_va_vpn(va, 1));
        sf_pte_t level1_pte =  sf_vm_read_pte(vm, level1_pte_pa);

        if(!sf_pte_is_present(level1_pte)) {
            sf_va_t span = sf_va_level_span(1);
            va = (va / span + 1) * span;
            continue;
        }

        sf_frame_t level0_frame = sf_pte_frame(level1_pte);
        if(
            (sf_pte_flags(level1_pte) != SF_PTE_V) ||
            (level0_frame >= SF_NUM_FRAME) ||
            (!sf_frame_allocator_is_allocated(&vm->frames, level0_frame)) ||
            (level0_frame == vm->root_frame || level0_frame == level1_frame)
            ){
                return SF_VM_INVALID_ADDRESS;
        }
        sf_pa_t level0_pte_pa = sf_pte_address(level0_frame, sf_va_vpn(va, 0));
        sf_pte_t level0_pte =  sf_vm_read_pte(vm, level0_pte_pa);

        if(!sf_pte_is_present(level0_pte)) {
            va += SF_PAGE_SIZE;
            continue;
        }

        sf_frame_t frame;
        uint64_t permissions;
        sf_vm_result_t result = sf_vm_lookup_page(vm, va, &frame, &permissions);
        
        if(result == SF_VM_OK){
            *out_va = va;
            return result;
        } else if(result == SF_VM_PAGE_FAULT){
            va += SF_PAGE_SIZE;
            continue;
        } else{
            return result;
        }
    }

    return SF_VM_PAGE_FAULT;
}

