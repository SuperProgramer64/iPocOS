/* 22G100 MediaTek HCI: a locally unsupported optional command does not
 * prevent discovery. The command table and the controller's reports are
 * otherwise preserved. */
#include <mach/mach.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <ptrauth.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>

typedef void (*init_step_t)(void);
typedef void (*completion_t)(int);
typedef int (*submit_t)(unsigned, completion_t, ...);
typedef void (*advance_t)(int, const char *);
typedef void (*fail_t)(void *, int);

static intptr_t slide;
static const uintptr_t stepAddress = 0x1001d89d4;
static const uintptr_t entryAddress = 0x1009dec78;

#define function_at(type, address) ((type)ptrauth_sign_unauthenticated( \
    (void *)(slide + (address)), ptrauth_key_function_pointer, 0))

static void note(const char *message)
{
    sysctlbyname("kern.hakios.say", NULL, NULL, (void *)message, strlen(message));
}

static void initializeOptionalReporting(void)
{
    submit_t submit = function_at(submit_t, 0x100031fb8);
    completion_t completion = function_at(completion_t, 0x1001d96c8);
    int status = submit(0x7c, completion, (uint64_t)1);
    if (status == 628) {
        advance_t advance = function_at(advance_t, 0x1001d607c);
        advance(0, "MediaTek optional erroneous data reporting unsupported");
        note("BT18 skipped unsupported optional erroneous data reporting");
    } else if (status != 0) {
        fail_t fail = function_at(fail_t, 0x100299854);
        void *state = *(void **)(slide + 0x100a492d8);
        fail(state, status);
    }
}

static int unsupportedVendorDiagnostics(void *controller, bool enabled)
{
    (void)controller;
    (void)enabled;
    return 2; /* The native vendor dispatcher uses 2 for unavailable commands. */
}

static void replaceVendorDiagnostics(void)
{
    static const uintptr_t methodEntry = 0x1009e71c0;
    static const uintptr_t originalMethod = 0x100359f9c;
    uintptr_t *entry = (void *)(slide + methodEntry);
    if ((uintptr_t)ptrauth_strip((void *)*entry, ptrauth_key_function_pointer) !=
        slide + originalMethod) {
        note("BT18 vendor diagnostics method guard failed");
        return;
    }
    vm_address_t page = (vm_address_t)entry & ~(vm_page_size - 1);
    if (vm_protect(mach_task_self(), page, vm_page_size, false,
        VM_PROT_READ | VM_PROT_WRITE | VM_PROT_COPY) != KERN_SUCCESS) {
        note("BT18 vendor diagnostics method unavailable for update");
        return;
    }
    void *replacement = ptrauth_strip((void *)unsupportedVendorDiagnostics,
        ptrauth_key_function_pointer);
    *entry = (uintptr_t)ptrauth_sign_unauthenticated(replacement,
        ptrauth_key_function_pointer, ptrauth_blend_discriminator(entry, 0x4dd3));
    vm_protect(mach_task_self(), page, vm_page_size, false, VM_PROT_READ);
    note("BT18 reports Broadcom diagnostics unavailable on MediaTek");
}

static int unsupportedBroadcomCommand(void)
{
    return 628; /* OI_STATUS: this controller does not implement the command. */
}

static void replaceBroadcomCommands(void)
{
    const uintptr_t imageBase = slide + 0x100000000;
    enum { commandCount = 0x948 / sizeof(uintptr_t) };
    uintptr_t *commands = (void *)(slide + 0x1009df458);

    /* _BCM_Register copies exactly this table. Event parsers, the standard
     * HCI command queue and the controller's capability bits are separate. */
    uint64_t fingerprint = UINT64_C(14695981039346656037);
    unsigned implemented = 0;
    for (unsigned i = 0; i < commandCount; ++i) {
        uint32_t offset = 0;
        if (commands[i]) {
            uintptr_t target = (uintptr_t)ptrauth_strip((void *)commands[i],
                ptrauth_key_function_pointer);
            if (target < imageBase + 0x2a000 || target >= imageBase + 0x21c000) {
                note("BT18 Broadcom command address guard failed");
                return;
            }
            offset = (uint32_t)(target - imageBase);
            ++implemented;
        }
        for (unsigned byte = 0; byte < sizeof(offset); ++byte)
            fingerprint = (fingerprint ^ ((offset >> (8 * byte)) & 0xff)) * UINT64_C(1099511628211);
    }
    if (implemented != 248 || fingerprint != UINT64_C(0xbf9344a6e9e9e4ff)) {
        note("BT18 Broadcom command table fingerprint guard failed");
        return;
    }
    vm_address_t page = (vm_address_t)commands & ~(vm_page_size - 1);
    vm_address_t end = ((vm_address_t)(commands + commandCount) + vm_page_size - 1) &
        ~(vm_page_size - 1);
    if (vm_protect(mach_task_self(), page, end - page, false,
        VM_PROT_READ | VM_PROT_WRITE | VM_PROT_COPY) != KERN_SUCCESS) {
        note("BT18 Broadcom command table unavailable for update");
        return;
    }
    const uintptr_t replacement = (uintptr_t)unsupportedBroadcomCommand;
    for (unsigned i = 0; i < commandCount; ++i)
        if (commands[i])
            commands[i] = replacement;
    vm_protect(mach_task_self(), page, end - page, false, VM_PROT_READ);
    note("BT18 reports 248 Broadcom operations unavailable on MediaTek");
}

static void finishH4VendorShutdown(void)
{
    /* H4 still runs its native transport close. There is no additional
     * vendor-specific shutdown operation for this transport. */
}

static void provideH4ShutdownCallback(void)
{
    const uintptr_t driverAddress = 0x100a3bd40;
    const uint8_t *driver = (void *)(slide + driverAddress);
    uintptr_t *callback = (void *)(slide + driverAddress + 0x60);
    uintptr_t close = *(const uintptr_t *)(driver + 0x20);
    if (*(const uint32_t *)driver != 1 || *callback ||
        (uintptr_t)ptrauth_strip((void *)close, ptrauth_key_function_pointer) !=
        (uintptr_t)slide + 0x10012799cUL) {
        note("BT18 H4 shutdown callback guard failed");
        return;
    }
    *callback = (uintptr_t)finishH4VendorShutdown;
    note("BT18 optional H4 shutdown callback installed");
}

static void installForImage(const struct mach_header *image, intptr_t imageSlide)
{
    static const uint8_t uuid[16] = {
        0x66, 0xa0, 0x4c, 0xde, 0x59, 0x9c, 0x31, 0x8c,
        0xae, 0x20, 0x80, 0x4e, 0x25, 0x38, 0xf3, 0x86
    };
    if (!image || image->magic != MH_MAGIC_64 || image->filetype != MH_EXECUTE)
        return;
    const struct mach_header_64 *header = (const void *)image;
    const uint8_t *commandAt = (const uint8_t *)(header + 1);
    const uint8_t *limit = commandAt + header->sizeofcmds;
    bool matches = false;
    for (uint32_t i = 0; i < header->ncmds && commandAt + sizeof(struct load_command) <= limit; ++i) {
        const struct load_command *command = (const void *)commandAt;
        if (command->cmdsize < sizeof(*command) || command->cmdsize > (size_t)(limit - commandAt))
            return;
        if (command->cmd == LC_UUID && command->cmdsize == sizeof(struct uuid_command)) {
            matches = !memcmp(((const struct uuid_command *)command)->uuid, uuid, sizeof(uuid));
            break;
        }
        commandAt += command->cmdsize;
    }
    if (!matches)
        return;

    slide = imageSlide;
    init_step_t *entry = (void *)(slide + entryAddress);
    if ((uintptr_t)ptrauth_strip(*entry, ptrauth_key_function_pointer) != slide + stepAddress) {
        note("BT18 optional step table guard failed");
        return;
    }
    vm_address_t page = (vm_address_t)entry & ~(vm_page_size - 1);
    if (vm_protect(mach_task_self(), page, vm_page_size, false,
        VM_PROT_READ | VM_PROT_WRITE | VM_PROT_COPY) != KERN_SUCCESS) {
        note("BT18 optional step table unavailable for update");
        return;
    }
    *entry = initializeOptionalReporting;
    vm_protect(mach_task_self(), page, vm_page_size, false, VM_PROT_READ);
    note("BT18 optional HCI step adapter active");
    replaceVendorDiagnostics();
    replaceBroadcomCommands();
    provideH4ShutdownCallback();
}

__attribute__((constructor)) static void install(void)
{
    int ready = 0;
    size_t size = sizeof(ready);
    if (strcmp(getprogname(), "bluetoothd") != 0 ||
        sysctlbyname("kern.hakios.bt_ready", &ready, &size, NULL, 0) || ready != 1)
        return;
    _dyld_register_func_for_add_image(installForImage);
}
