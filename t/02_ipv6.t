#!/usr/bin/env perl
use strict;
use warnings;
use Test::More tests => 2;

# Check if test_poptrie binary exists
ok(-x './test_poptrie', 'test_poptrie binary exists and is executable');

# Run the test
system("./test_poptrie ipv6");
is($?, 0, 'ipv6 tests pass');
