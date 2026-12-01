#include <stdio.h>
#include <string.h>

#include "picker/picker.h"

int main(void)
{
    picker_t picker = {0};
    if (picker_set_cidr(&picker, "192.0.2.0/24") != PICKER_OK ||
        picker_add_port(&picker, 80) != PICKER_OK ||
        picker_add_port(&picker, 443) != PICKER_OK ||
        picker_set_flags(&picker, PICKER_FLAG_NONE) != PICKER_OK ||
        picker_init(&picker) != PICKER_OK) {
        fprintf(stderr, "picker error: %d\n", (int)picker_get_error(&picker));
        picker_clear(&picker);
        return 1;
    }

    for (unsigned int i = 0; i < 10; ++i) {
        ipv4_t ip;
        uint16_t port;
        if (picker_pick(&picker, &ip, &port) != PICKER_OK)
            break;
        char text[16];
        if (ipv4_repr(ip, text, sizeof text))
            printf("%s:%u\n", text, (unsigned)port);
    }

    char state[65536];
    if (picker_dump_state(&picker, state, (uint32_t)sizeof state) == PICKER_OK) {
        printf("resume state: %s\n", state);
        if (picker_resume_state(&picker, state, (uint32_t)strlen(state)) != PICKER_OK)
            fprintf(stderr, "picker resume error: %d\n", (int)picker_get_error(&picker));
    }

    picker_clear(&picker);
    return 0;
}
