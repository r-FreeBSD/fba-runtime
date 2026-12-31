#define main fba_program_main
#include "../src/fba.c"
#undef main
#include <assert.h>

int main(void)
{
	assert(valid_id("org.r-freebsd.SelectionTest"));
	assert(!valid_id("org.r-freebsd../outside"));
	assert(!valid_id("org.r-freebsd.a..b"));
	assert(!valid_id("org.r-freebsd.a/b"));
	assert(!valid_id("org.r-freebsd.a%2Fb"));
	assert(valid_deployment("root"));
	assert(valid_deployment("revision-aB09zZ"));
	assert(!valid_deployment(""));
	assert(!valid_deployment("../root"));
	assert(!valid_deployment("revision-../abc"));
	assert(!valid_deployment("revision-abc/12"));
	assert(!valid_deployment("revision-abc123/.."));
	assert(!valid_deployment("revision-abc12"));
	assert(!valid_deployment("revision-abc1234"));
	assert(release_compatible("15.1-RELEASE", "15.1-RELEASE"));
	assert(release_compatible("15.1-RELEASE", "15.1-RELEASE-p8"));
	assert(release_compatible("15.1-RELEASE-p8", "15.1-RELEASE"));
	assert(release_compatible("15.1-RELEASE", "15.2-RELEASE-p1"));
	assert(release_compatible("15.1-RELEASE", "15.10-RELEASE"));
	assert(release_compatible("15.1-RELEASE", "15.1-STABLE"));
	assert(release_compatible("15.1-STABLE", "15.2-RELEASE"));
	assert(!release_compatible("15.1-STABLE", "15.1-RELEASE"));
	assert(!release_compatible("15.2-RELEASE", "15.1-RELEASE-p8"));
	assert(!release_compatible("15.1-RELEASE", "16.0-RELEASE"));
	assert(!release_compatible("15.1-RELEASE", "14.4-RELEASE"));
	assert(release_compatible("16.0-CURRENT", "16.0-CURRENT"));
	assert(!release_compatible("16.0-RELEASE", "16.0-CURRENT"));
	assert(!release_compatible("16.0-CURRENT", "16.0-RELEASE"));
	assert(!release_compatible("15.1-RELEASED", "15.1-RELEASE"));
	assert(!release_compatible("15-RELEASE", "15.1-RELEASE"));
	assert(!release_compatible("", "15.1-RELEASE"));
	assert(!release_compatible("15.99999999999999999999-RELEASE", "15.1-RELEASE"));
	char good[] = "block drop all\nanchor \"fba/*\" all {\n}\npass all flags S/SA keep state (if-bound)\n";
	char floating[] = "block drop all\nanchor \"fba/*\" all {\n}\npass all keep state\n";
	char late_hook[] = "block drop all\npass all keep state (if-bound)\nanchor \"fba/*\" all {\n}\n";
	char quick_hook[] = "block drop all\nanchor \"fba/*\" quick all {\n}\npass all keep state (if-bound)\n";
	char implicit_pass[] = "anchor \"fba/*\" all {\n}\npass all keep state (if-bound)\n";
	char identity[] = "block drop all\nanchor \"fba/*\" all {\n}\npass out all user root keep state (if-bound)\n";
	char nested[] = "block drop all\nanchor \"fba/*\" all {\n}\nanchor \"other\" all {\n  pass all keep state\n}\n";
	char labelled[] = "block drop all\nanchor \"fba/*\" all {\n}\npass all keep state label \"keep state (if-bound)\"\n";
	char limited[] = "block drop all\nanchor \"fba/*\" all {\n}\npass all keep state (max 100, if-bound)\n";
	char overload[] = "block drop all\nanchor \"fba/*\" all {\n}\npass all keep state (source-track rule, max-src-conn-rate 5/1, overload <if-bound> flush)\n";
	assert(!host_filter_compatible(overload));
	assert(!host_filter_compatible(labelled));
	assert(host_filter_compatible(limited));
	assert(host_filter_compatible(good));
	assert(!host_filter_compatible(floating));
	assert(!host_filter_compatible(late_hook));
	assert(!host_filter_compatible(quick_hook));
	assert(!host_filter_compatible(implicit_pass));
	assert(!host_filter_compatible(identity));
	assert(!host_filter_compatible(nested));
	assert(reserved_state_exists("vtnet0 tcp 192.168.122.103:1234 (10.253.0.2:5678) -> 1.1.1.1:443\n"));
	assert(!reserved_state_exists("vtnet0 tcp 10.253.0.20:1234 -> 1.1.1.1:443\n"));
	assert(!reserved_state_exists("vtnet0 tcp 110.253.0.2:1234 -> 1.1.1.1:443\n"));
	assert(!reserved_state_exists(""));
	puts("host-policy contract and reserved-state checks passed");
	return 0;
}
