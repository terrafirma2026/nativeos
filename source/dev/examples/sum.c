#include <stdio.h>
#define COUNT 4

int total(int *p, int count) {
    int sum = 0;
    for (int i = 0; i < count; i++) sum += p[i];
    return sum;
}

int main(void) {
    int values[] = { 3, 5, 8, 13 };
    puts("Sum of four integers");
    return total(values, COUNT);
}
