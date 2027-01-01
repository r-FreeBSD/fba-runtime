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
	assert(reserved_state_exists("vtnet0 tcp 192.168.122.103:1234 (10.253.0.2:5678) -> 1.1.1.1:443\n", "10.253.0.2"));
	assert(!reserved_state_exists("vtnet0 tcp 10.253.0.20:1234 -> 1.1.1.1:443\n", "10.253.0.2"));
	assert(!reserved_state_exists("vtnet0 tcp 110.253.0.2:1234 -> 1.1.1.1:443\n", "10.253.0.2"));
	assert(!reserved_state_exists("", "10.253.0.2"));
	char dev[] = "/tmp/fba-dev-XXXXXX", path[PATH_MAX], source[64], relative[32], expected[64];
	assert(mkdtemp(dev) != NULL);
	snprintf(path, sizeof(path), "%s/dri", dev);
	assert(mkdir(path, 0700) == 0);
	snprintf(path, sizeof(path), "%s/dri/renderD128", dev);
	assert(symlink("../drm/128", path) == 0);
	assert(resolve_render_node(dev, "renderD128", source, relative) == 1);
	snprintf(expected, sizeof(expected), "%s/drm/128", dev);
	assert(!strcmp(source, expected) && !strcmp(relative, "drm/128"));
	assert(unlink(path) == 0 && symlink("../drm/0", path) == 0);
	assert(resolve_render_node(dev, "renderD128", source, relative) == 0);
	assert(unlink(path) == 0 && symlink("../mem", path) == 0);
	assert(resolve_render_node(dev, "renderD128", source, relative) == 0);
	assert(unlink(path) == 0);
	assert(resolve_render_node(dev, "renderD128", source, relative) == -1);
	int node = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
	assert(node != -1 && close(node) == 0);
	assert(resolve_render_node(dev, "renderD128", source, relative) == 1);
	assert(!strcmp(source, path) && !strcmp(relative, "dri/renderD128"));
	assert(unlink(path) == 0);
	snprintf(path, sizeof(path), "%s/dri", dev);
	assert(rmdir(path) == 0 && rmdir(dev) == 0);
	assert(reserved_state_exists("em0 tcp 10.253.0.6:1234 -> 1.1.1.1:443\n", "10.253.0.6"));
	AppNetwork net = { 0 };
	network_addresses(&net, 0);
	assert(!strcmp(net.gateway, "10.253.0.1") && !strcmp(net.guest_address, "10.253.0.2"));
	network_addresses(&net, 1);
	assert(!strcmp(net.gateway, "10.253.0.5") && !strcmp(net.guest_address, "10.253.0.6"));
	network_addresses(&net, FBA_LEASES - 1);
	assert(!strcmp(net.gateway, "10.253.0.253") && !strcmp(net.guest_address, "10.253.0.254"));
	char first[128], second[128];
	assert(app_jail_name(first, sizeof(first), "org.r-freebsd.HelloUI") && !strcmp(first, "fba_HelloUI"));
	assert(app_jail_name(first, sizeof(first), "org.r-freebsd.foo.bar"));
	assert(app_jail_name(second, sizeof(second), "org.r-freebsd.foo-bar"));
	assert(!strcmp(first, "fba_foo_bar") && !strcmp(second, "fba_foo-bar"));
	assert(!app_jail_name(first, 8, "org.r-freebsd.HelloUI"));
	SessionRecord record;
	const char *jailname = "fba_HelloUI";
	assert(parse_session("fba-session-2 org.r-freebsd.HelloUI -1 0\n", jailname, &record) &&
	    record.lease == -1 && record.phase == NETWORK_RESERVED);
	assert(parse_session("fba-session-2 org.r-freebsd.HelloUI 3 1\n", jailname, &record) &&
	    record.lease == 3 && record.phase == NETWORK_CREATING);
	assert(parse_session("fba-session-2 org.r-freebsd.HelloUI 3 2\n", jailname, &record) &&
	    record.lease == 3 && record.phase == NETWORK_TAGGED);
	assert(parse_session("fba-session-2 org.r-freebsd.HelloUI -2 0\n", jailname, &record) &&
	    record.lease == USER_NETWORK_LEASE && record.phase == NETWORK_RESERVED);
	assert(parse_session("fba-session-2 org.r-freebsd.HelloUI -2 2\n", jailname, &record) &&
	    record.lease == USER_NETWORK_LEASE && record.phase == NETWORK_TAGGED);
	const char *damaged[] = { "", "fba-session-2 org.r-freebsd.Other -1 0\n",
	    "fba-session-2 org.r-freebsd.HelloUI -1\n", "fba-session-2 org.r-freebsd.HelloUI -1 1\n",
	    "fba-session-2 org.r-freebsd.HelloUI -3 0\n", "fba-session-2 org.r-freebsd.HelloUI 64 0\n",
	    "fba-session-2 org.r-freebsd.HelloUI 0 3\n", "fba-session-2 org.r-freebsd.HelloUI 0 2 extra\n" };
	for (size_t i = 0; i < sizeof(damaged) / sizeof(damaged[0]); i++)
		assert(!parse_session(damaged[i], jailname, &record));
	puts("host-policy contract and reserved-state checks passed");
	return 0;
}
