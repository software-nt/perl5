BEGIN {
    chdir 't' if -d 't';
    require './test.pl';
}

use strict;
use warnings;
use Config;
use File::Spec;
use File::Basename qw(dirname);

my $bin = dirname($^X);
BEGIN { plan skip_all => 'Windows only' unless $^O eq 'MSWin32' }
plan skip_all => 'requires the shared legacy runtime launcher'
    unless $Config{archname} =~ /-(?:crtdll|msvcrt)\z/
        && -f File::Spec->catfile($bin, $Config{archname}, 'perlexe-start.dll');
use Win32;
use File::Temp qw(tempdir);
use Fcntl qw(O_RDWR O_CREAT O_TRUNC O_BINARY);
use PerlIO;
use Cwd qw(getcwd);

my @os = Win32::GetOSVersion();
my $crtdll = $os[4] == 2 && $os[1] == 3 && $os[2] < 50;
like($Config{archname}, $crtdll ? qr/-crtdll\z/ : qr/-msvcrt\z/,
     'OS selects the matching CRT architecture');
like($INC{'Config.pm'}, qr/\Q$Config{archname}\E/, 'Config matches the selected core');
my $foreign = $crtdll ? 'msvcrt' : 'crtdll';
ok(!grep(/MSWin32.*-\Q$foreign\E(?:[\\\/]?|\z)/, @INC),
   'the other CRT module set is absent from the default search path');

sub child {
    my ($exe, @args) = @_;
    open my $pipe, '-|', $exe, @args or die "$exe: $!";
    binmode($pipe);
    my $output = do { local $/; <$pipe> };
    close($pipe);
    return ($output, $? >> 8);
}
my $cwd = getcwd();
my $temporary = tempdir(CLEANUP => 1);
END { chdir($cwd) if defined $cwd }
chdir($temporary) or die $!;
for my $name ('runtime-one.txt', 'runtime-two.txt') {
    open my $file, '>', $name or die $!;
    close($file) or die $!;
}
my @args = ('with spaces', '', 'tail\\', 'runtime-*.txt', "tab\there");
my ($output, $exit) = child($^X, '-e',
    'print join(q(:),map {unpack(q(H*),$_)} @ARGV)', @args);
is($output, join(':', map { unpack('H*', $_) } @args),
   'normal CRT argument parsing preserves spaces, empty arguments and literal globs');
is($exit, 0, 'recursive console launcher exits normally');
($output, $exit) = child($^X, '-e', 'print q(flushed);exit 37');
is($output, 'flushed', 'CRT output is flushed on exit');
is($exit, 37, 'CRT exit status is preserved');
{
    local $ENV{PERL5LIB} = File::Spec->catdir($bin, '..', 'lib',
        $Config{archname} =~ s/-(?:crtdll|msvcrt)\z/-$foreign/r);
    ($output, $exit) = child($^X, '-T', '-MConfig', '-e', 'print $Config{archname}');
    is($exit, 0, 'taint mode starts with a clean library configuration');
    is($output, $Config{archname}, 'taint mode ignores a foreign PERL5LIB');
}
my $wperl = File::Spec->catfile($bin, 'wperl.exe');
ok(-f $wperl, 'shared GUI executable is packaged');
($output, $exit) = child($wperl, '-e', 'print q(gui pipe);exit 19');
is($output, 'gui pipe', 'GUI executable retains redirected output');
is($exit, 19, 'GUI executable retains exit status');

my $globber = File::Spec->catfile($bin, 'perlglob.exe');
($output, $exit) = child($globber, 'runtime-*.txt');
is($exit, 0, 'glob helper uses the selected CRT startup');
ok(eq_array([sort split /\0/, $output], ['runtime-one.txt', 'runtime-two.txt']),
          'glob helper retains native wildcard expansion');
{
    use open IO => ':stdio';
    sysopen my $file, 'position.bin', O_RDWR | O_CREAT | O_TRUNC | O_BINARY or die $!;
    ok(grep($_ eq 'stdio', PerlIO::get_layers($file)), 'position test uses CRT stdio');
    SKIP: {
        skip 'old CRTDLL has a 32-bit buffered position', 3 if $crtdll;
        my $offset = 3 * 1024 * 1024 * 1024 + 123;
        ok(seek($file, $offset, 0), 'buffered seek beyond 2 GiB');
        is(tell($file), $offset, 'buffered tell beyond 2 GiB');
        is(-s 'position.bin', 0, 'position test allocates no large file');
    }
    close($file) or die $!;
}
chdir($cwd) or die $!;
done_testing();
