#!/usr/bin/env perl
use strict;
use warnings;
use Test::More tests => 2;

ok(-x './test_poptrie', 'test_poptrie binary exists and is executable');
system("./test_poptrie edge");
is($?, 0, 'API edge-case tests pass');
