__attribute__((objc_root_class))
@interface Greeting
+ (const char *)language;
@end

@implementation Greeting
+ (const char *)language { return "Objective-C"; }
@end

extern int fba_probe(const char *language);

int main(void)
{
    return fba_probe([Greeting language]);
}
