#!./perl

BEGIN {
    chdir 't' if -d 't';
    @INC = '../lib';
    require "./test.pl";
    require Config;
    $Config::Config{d_pseudofork}
        or skip_all("no pseudo-fork");
    eval 'use Errno';
    die $@ if $@ and !is_miniperl();
}

require Win32;
my $runperl_args = {};
# COMMAND.COM cannot merge stderr with stdout using test.pl's 2>&1 syntax.
$runperl_args->{stderr} = 0 if (Win32::GetOSVersion())[4] == 1;

# [perl #77672] backticks capture text printed to stdout when working
# with multiple threads on windows
watchdog(20); # before the fix this would often lock up

fresh_perl_like(<<'PERL', qr/\A[z\n]+\z/, $runperl_args, "popen and threads");
if (!defined fork) { die "can't fork" }
for(1..100) {
  print "zzzzzzzzzzzzz\n";
  my $r=`perl -v`;
  print $r if($r=~/zzzzzzzzzzzzz/);
}
PERL

watchdog(0);

done_testing();
