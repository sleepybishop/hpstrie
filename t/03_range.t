#!/usr/bin/env perl
use strict;
use warnings;
use Test::More tests => 2;

ok(-x './test_range_array', 'test_range_array binary exists and is executable');
system("./test_range_array");
is($?, 0, 'range-array tests pass');
