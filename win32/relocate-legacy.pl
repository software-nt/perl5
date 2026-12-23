# Update generated SDK paths after moving a dual-runtime package. Runtime
# module lookup already follows the core DLL and needs no relocation step.
use strict;
use warnings;

(my $root = $^X) =~ tr{\\}{/};
$root =~ s{/[^/]+\z}{} or die "cannot locate executable directory\n";
$root =~ s{/bin\z}{}i or die "run with the packaged bin/perl.exe\n";
opendir my $lib, "$root/lib" or die "$root/lib: $!";
my @arches = sort grep { /\AMSWin32-.+-(?:msvcrt|crtdll)\z/ } readdir($lib);
closedir($lib);
die "no CRT-specific libraries found\n" unless @arches == 2;

for my $arch (@arches) {
    my $record = "$root/lib/$arch/CORE/legacy-prefix.txt";
    open my $input, '<:raw', $record or die "$record: $!";
    my $previous = <$input>;
    close($input);
    $previous =~ s/[\r\n]+\z//;
    die "empty SDK prefix\n" unless length $previous;
    $previous =~ tr{\\}{/};
    my %substitutions;
    for my $pair (["$previous/bin/$arch", "$root/bin"], [$previous, $root]) {
        my ($old, $new) = @$pair;
        my $windows = $old;
        $windows =~ tr{/}{\\};
        (my $escaped = $windows) =~ s/\\/\\\\/g;
        $substitutions{$_} = $new for ($old, $windows, $escaped);
    }
    my $pattern = join '|', map { quotemeta($_) }
        sort { length($b) <=> length($a) } keys %substitutions;
    for my $name ('Config.pm', 'Config_heavy.pl') {
        my $path = "$root/lib/$arch/$name";
        open my $file, '<:raw', $path or die "$path: $!";
        my $text = do { local $/; <$file> };
        close($file);
        my $before = $text;
        $text =~ s/($pattern)/
            my $replacement = $substitutions{$1};
            $replacement =~ s{'}{\\'}g if $name eq 'Config.pm';
            $replacement;
        /ge;
        if ($text ne $before) {
            open $file, '>:raw', $path or die "$path: $!";
            print {$file} $text or die "$path: $!";
            close($file) or die "$path: $!";
        }
    }
    if ($previous ne $root) {
        open my $file, '>:raw', $record or die "$record: $!";
        print {$file} "$root\n" or die "$record: $!";
        close($file) or die "$record: $!";
    }
    print "$arch SDK prefix: $root\n";
}
