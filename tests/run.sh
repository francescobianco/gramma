#!/bin/sh
# Sentences the knowledge must decode are 't' lines inside know/*.txt.
# Here: those, plus the circuit itself, exercised on a throwaway copy.
fail=0
ok()  { echo "ok   $1"; }
bad() { echo "FAIL $1"; fail=1; }
has() { if echo "$2" | grep -qF -- "$3"; then ok "$1"; else bad "$1"; echo "$2" | sed 's/^/     /'; fi; }
not() { if echo "$2" | grep -qF -- "$3"; then bad "$1"; echo "$2" | sed 's/^/     /'; else ok "$1"; fi; }

./gramma -k know -t || fail=1

d=$(mktemp -d)
cp know/it.txt "$d/"
g="./gramma -k $d"

# holes
has "unknown word is a question" "$($g lo zorp dorme)"    "? word zorp left=DET[def,m,s] right=V[pres,3,s] fits=N"
has "missing rule is a question" "$($g il gatto il cane)" "? rule NP NP"
has "a phrase is not a sentence" "$($g il gatto nero)"    "? rule NP"
not "only a root category fits"  "$($g il cane zorp)"     "fits=ADJ"

# hypotheses
printf 'il gatto dorme\nil cane blip\nil blip dorme e il gatto mangia\nxx yy zz\n' > "$d/corpus"
out=$($g -l it -S -c "$d/corpus")
has "makes a hypothesis alone"   "$out" "learned <self> w? blip V"
has "asks to confirm it"         "$out" "? confirm w? blip V"
has "counts what rests on it"    "$out" "4 sentences, 1 decoded, 1 decoded but to check, 2 need the pump (50%)"
has "hypothesis shows in meaning" "$($g il cane blip)" "= blip?(subj: dog[m,s](det: the[def,m,s]))"
has "cannot confirm on a hypothesis" "$($g -l it -C "il cane blip")" "cannot confirm"
out=$($g -l it -s "il cane blip" -a "w blip V bark pres,3,s")
has "a fact replaces hypotheses" "$out" "replaces 1 hypothesis"
has "the sentence is taken again" "$out" "snapshot: il cane blip => bark[pres,3,s](subj: dog[m,s](det: the[def,m,s]))"
not "no hypothesis left"         "$(cat $d/it.learned.txt)" "w? blip"

# rules have no order: a learned rule works wherever it applies
$g -l it -a "w sul PREPDET on def,m,s" >/dev/null
$g -l it -a "w letto N bed m,s" >/dev/null
$g -l it -a "r PP = prep:PREPDET N!" >/dev/null
out=$($g -l it -s "il gatto dorme sul letto" -a "r S = S! at:PP")
has "learned rule applies"       "$out" "snapshot: il gatto dorme sul letto => sleep[pres,3,s](subj: cat[m,s](det: the[def,m,s]), at: bed[m,s](prep: on[def,m,s]))"

# certainty: a line is stopped only by something at least as certain as itself
has "confirm a sentence"         "$($g -l it -C "il cane blip")" "confirmed <pump> il cane blip => bark"
has "confirmed test stops a stated line" "$($g -l it -a "r S = x:DET y:N V!")" "rejected: it breaks what was confirmed"
has "a snapshot does not: it moves" "$($g -l it -a "r S = subj:NP V! x:PREPDET y:N")" "meaning moved: il gatto dorme sul letto"
$g -l it -r "r S = subj:NP V! x:PREPDET y:N" >/dev/null
$g -l it -s "il cane vede blop" -a "w? blop N" >/dev/null
has "a snapshot stops a hypothesis" "$($g -l it -a "w? blop Q")" "rejected: a hypothesis may not move what is already decoded"
has "invalid line refused"       "$($g -l it -a "w gatto" 2>/dev/null)" "rejected: not a valid line"
has "revoke reopens what depended on it" "$($g -l it -r "w letto N bed m,s")" "reopened: il gatto dorme sul letto"
$g -t >/dev/null && ok "knowledge still consistent" || bad "knowledge still consistent"

# v3: morphology, agreement, cost, restatement, on a second throwaway copy
e=$(mktemp -d)
cp know/it.txt "$e/"
h="./gramma -k $e"
has "a lemma gives every form"   "$($h i gatti neri dormono)" "= sleep[pres,3,p](subj: cat[m,p](det: the[def,m,p], mod: black[m,p]))"
has "disagreement is a question" "$($h il gatti nero dormono)" "? agree num il[s] gatti[p] nero[s]"
has "and still a sentence"       "$($h il gatti nero dormono)" "= sleep[pres,3,p]"
has "subject and verb agree"     "$($h io dorme)" "? agree pers io[1] dorme[3]"
not "coordination is plural"     "$($h il cane e il gatto dormono)" "? agree"
has "cannot confirm a doubt"     "$($h -l it -C "io dorme")" "cannot confirm"
has "a text is many sentences"   "$($h "il gatto dorme. Il cane dorme!" | grep -c '^= ')" "2"

c=$(mktemp)
printf 'il cane salta\ni cani saltano\n' > "$c"
out=$($h -l it -S -c "$c")
has "one form supposes the lemma" "$out" "learned <self> l? salt V - iare"
has "the lemma reads other forms" "$out" "check i cani saltano"
out=$($h -l it -s "i cani saltano" -a "l salt V jump are")
has "a stated lemma settles it"  "$out" "replaces 1 hypothesis"
has "all its forms are facts"    "$($h noi saltiamo)" "= jump[pres,1,p](subj: we[1,p])"
rm -f "$c"

$h -l it -a "w! grande ADJ huge s" >/dev/null
has "a restatement replaces a fact" "$($h il cane grande dorme)" "mod: huge[s]"
$h -l it -r "w! grande ADJ huge s" >/dev/null
has "and can be taken back"      "$($h il cane grande dorme)" "mod: big[s]"
$h -l it -a "r S = who:NP V! %-1" >/dev/null
has "a cheaper rule is preferred" "$($h il gatto dorme)" "= sleep[pres,3,s](who: cat"
has "lemma needs its paradigm"   "$($h -l it -a "l cant V sing nope" 2>/dev/null)" "rejected: not a valid line"
rm -rf "$e"

# v4: defaults, derivation, prefixes, abbreviations, ties, dialogue
f=$(mktemp -d)
cp know/it.txt know/en.txt "$f/"
k="./gramma -k $f"
has "a silent noun is third person" "$($k il gatto mangio)" "? agree pers gatto[3] mangio[1]"
has "derivation by prefix"       "$($k il gatto rimangia il pesce)" "= eat+again[pres,3,s](subj: cat"
has "derivation by suffix"       "$($k neramente)" 'ADV "neramente" = black+ly'
$k -l it -a "p part = ge_t:pp" >/dev/null
$k -l it -a "l mach V make part" >/dev/null
has "a paradigm may prefix"      "$($k -l it gemacht)" 'V "gemacht" = make [pp]'
has "an abbreviation keeps its dot" "$($k "Il sig. gatto dorme. Il cane dorme." | grep -c '^= ')" "2"

$k -l it -a "r S = obj:NP V!" >/dev/null
has "a tie is a question"        "$($k la mela mangia)" "? choose eat[pres,3,s](obj: apple[f,s](det: the[def,f,s]))"
has "an unseen reading is refused" "$($k -l it -C "la mela mangia" -m "nonsense")" "gramma does not see that reading"
out=$($k -l it -C "la mela mangia" -m "eat[pres,3,s](obj: apple[f,s](det: the[def,f,s]))")
has "confirming teaches the preference" "$out" "learned <pump> r S = obj:NP V/eat! %-1"
has "and confirms the reading"   "$out" "confirmed <pump> la mela mangia => eat[pres,3,s](obj: apple"
not "the tie is gone"            "$($k la mela mangia)" "? choose"
has "only for that word"         "$($k il gatto dorme)" "? choose sleep[pres,3,s](obj: cat"
$k -l it -r "r S = obj:NP V/eat! %-1" >/dev/null; $k -l it -r "r S = obj:NP V!" >/dev/null

out=$($k "Il gatto nero mangia il pesce. Chi mangia il pesce? Il gatto mangia il pesce? Cosa mangia il gatto? Il cane dorme? Il cane non dorme. Il cane dorme?" | grep '^»' | tr '\n' ' ')
has "remembers and answers"      "$out" "» ho capito » il gatto nero » sì » il pesce » non lo so » ho capito » no"
has "answers in the language asked" "$($k "Il gatto mangia il pesce. Who eats the fish?" | tail -n 1)" "» the cat"
rm -rf "$f"

# v5: generation, memory, is-a, alternating stems, silent features
m=$(mktemp -d)
cp know/it.txt know/en.txt know/ja.txt "$m/"
q="./gramma -k $m"
has "says it in another language" "$($q -T en "Il gatto nero mangia il pesce.")" "» the black cat eats the fish"
has "the verb follows its subject" "$($q -T en "i gatti neri dormono")" "» the black cats sleep"
has "word order is the target's"  "$($q -T it "the girl sees a red apple")" "» la bambina vede una mela rossa"
has "into a language without spaces" "$($q -T ja "Il gatto nero mangia il pesce.")" "» 黒い猫は魚を食べる"
has "and says what it left out"   "$($q -T ja "Il gatto nero mangia il pesce.")" "? left out 2 parts"
has "from a language without spaces" "$($q -T it "黒い猫が魚を食べる。")" "» gatto nero mangia pesce"
has "a missing word is a question" "$($q -T en "noi dormiamo")" "? word for we in en"
has "a missing rule is a question" "$($q -T en "il gatto è nero")" "? rule to say it in en"

$q -l it -a "i cat animal" >/dev/null
$q -l it -a "w animale N animal m,s" >/dev/null
out=$($q "Il gatto mangia il pesce. Un animale mangia il pesce? Un cane mangia il pesce?" | grep '^»' | tr '\n' ' ')
has "a narrower concept answers"  "$out" "» ho capito » sì » non lo so"

$q -R "Il cane dorme." >/dev/null
has "memory is written down"      "$(cat $m/it.memory.txt)" "f Il cane dorme."
has "and is there the next time"  "$($q "Chi dorme?" | tail -n 1)" "» il cane"

$q -l it -a "p uscire = o:pres,1,s i:pres,2,s e:pres,3,s 2iamo:pres,1,p 2ite:pres,2,p ono:pres,3,p" >/dev/null
$q -l it -a "l esc|usc V exit uscire" >/dev/null
has "a lemma may change its stem" "$($q noi usciamo)$($q il gatto esce)" "= exit[pres,1,p](subj: we[1,p])"
has "affix on affix"              "$($q il gatto ririmangia il pesce)" "= eat+again+again[pres,3,s]"
$q -l it -a "w gente N people f,s,(3)" >/dev/null
has "a silent feature is not shown" "$($q la gente dorme)" "= sleep[pres,3,s](subj: people[f,s](det"
has "but it agrees"               "$($q la gente dormo)" "? agree pers gente[3] dormo[1]"
rm -rf "$m"

# v6: consequences, learning from dialogue, memory that changes, cost of words
n=$(mktemp -d)
cp know/it.txt know/en.txt "$n/"
z="./gramma -k $n"
has "an implied subject is said"  "$($z -T en "mangio una mela")" "» i eat an apple"
has "and the verb follows it"     "$($z -T en "dormi?")" "» you sleep?"
has "a derived concept is said"   "$($z -T en "il gatto rimangia il pesce")" "» the cat reeats the fish"
has "a dearer word is understood" "$($z il micio dorme)" "= sleep[pres,3,s](subj: cat[m,s]"
has "but the plain one is said"   "$($z -T it "the cat sleeps")" "» il gatto dorme"

$z -l it -a 'c eat(subj: $x) => alive(subj: $x)' >/dev/null
has "a malformed consequence is refused" "$($z -l it -a 'c eat(subj: => x' 2>/dev/null)" "rejected: not a valid line"
out=$(printf 'Il gatto è un animale. Il gatto mangia il pesce. Un animale mangia il pesce? Il gatto è vivo? Il cane è vivo? Chi è vivo?\n:memory\n' | $z)
has "learns what a thing is from talk" "$(echo "$out" | grep '^»' | tr '\n' ' ')" "» ho capito » ho capito » sì » sì » non lo so » il gatto"
has "what follows is remembered as such" "$out" "  => user: "
out=$(printf 'Il cane dorme.\nIl cane non dorme.\nIl cane dorme?\n:memory\n:forget il cane non dorme\nIl cane dorme?\n' | $z -o anna)
has "the contrary takes its place" "$out" "» ho capito, non più: il cane dorme"
has "and answers accordingly"     "$(echo "$out" | grep '^»' | tr '\n' ' ')" "» no » ho capito » non lo so"
has "it knows who said it"        "$out" "anna: il cane non dorme"
printf 'Il gatto dorme.\n' | $z -R -o anna >/dev/null
has "and writes it down"          "$(cat $n/it.memory.txt)" "@origin anna"
printf ':forget il gatto dorme\n' | $z -R >/dev/null
not "forgetting reaches the file" "$(cat $n/it.memory.txt)" "f Il gatto dorme."
printf 'Il gatto è un animale.\n' | $z -R >/dev/null
has "what talk taught is kept"    "$(cat $n/it.learned.txt)" "i cat animal"

S="il cane e il gatto e la bambina dormono"
W="sleep[pres,3,p](subj: dog[m,s](det: the[def,m,s], and: cat[m,s](det: the[def,m,s], and: girl[f,s](det: the[def,f,s]))))"
has "a tie inside one rule"       "$($z "$S")" "? choose $W"
has "is settled by the sentence"  "$($z -l it -C "$S" -m "$W")" "confirmed <pump> $S => $W"
has "which then reads that way"   "$($z "$S" | grep '^=')" "= $W"
not "and asks no more"            "$($z "$S")" "? choose"
$z -l it -a "r S = S! CONJ and:S" >/dev/null
long=$(awk 'BEGIN { for (i = 0; i < 60; i++) printf "il gatto dorme e "; print "il cane dorme" }')
has "a long sentence in one piece" "$(echo "$long" | $z | grep -c '^= ')" "1"
long=$(awk 'BEGIN { for (i = 0; i < 100; i++) printf "il gatto dorme e "; print "il cane dorme" }')
has "too long is cut where allowed" "$(echo "$long" | $z | grep -c '^= ')" "2"
rm -rf "$n"

# v7: sounds, who is meant, exclusion, why, analogy, trust
v=$(mktemp -d)
cp know/it.txt know/en.txt "$v/"
y="./gramma -k $v"
has "a word changes before a sound" "$($y -T it "the girl drinks the water")" "» la bambina beve l'acqua"
has "only before that sound"      "$($y -T it "the cat sees an apple")" "» il gatto vede una mela"
out=$($y -T en "La bambina mangia una mela. Dorme? Il gatto la vede.")
has "who is not named is who was"  "$out" "» the girl sleeps?"
has "a pronoun is who was named"   "$out" "» the cat sees the girl"
has "and it says so"               "$out" "& obj: la bambina"
has "not when the verb says otherwise" "$($y -T en "Il gatto dorme. Mangio una mela.")" "» i eat an apple"
has "in dialogue too"              "$(printf 'Il gatto mangia il pesce. Dorme. Chi dorme?\n' | $y | tail -n 1)" "» il gatto"

$y -l it -a 'c sleep(subj: $x) => eat(subj: $x, neg: not)' >/dev/null
$y -l it -a 'c eat(subj: $x) => alive(subj: $x)' >/dev/null
out=$(printf 'Il cane dorme.\nIl cane mangia?\nIl cane mangia.\nIl cane dorme?\n:why il cane è vivo\n' | $y | grep '^»' | tr '\n' '|')
has "what follows may deny"        "$out" "» ho capito|» no|"
has "what cannot both be true"     "$out" "» ho capito, non più: il cane dorme|» non lo so|"
has "it says why"                  "$out" "» il cane è vivo <= il cane mangia (user)"

$y -l it -a '@trust anna 3' >/dev/null
printf 'Il gatto dorme.\n' | $y -R -o anna >/dev/null
out=$(printf 'Il gatto non dorme.\nIl gatto dorme?\n' | $y | grep '^»' | tr '\n' '|')
has "who counts more is not overwritten" "$out" "» ma il gatto dorme (anna)|» sì|"
has "who counts as much is"        "$(printf 'Il gatto non dorme.\n' | $y -o anna | grep '^»')" "» ho capito, non più: il gatto dorme"

S="il cane e il gatto e la bambina dormono"
W="sleep[pres,3,p](subj: dog[m,s](det: the[def,m,s], and: cat[m,s](det: the[def,m,s], and: girl[f,s](det: the[def,f,s]))))"
$y -l it -C "$S" -m "$W" >/dev/null
out=$($y "la bambina e il gatto e il cane mangiano")
has "a sentence shaped like a confirmed one" "$out" "& like: $S"
has "is read the same way"         "$out" "= eat[pres,3,p](subj: girl[f,s](det: the[def,f,s], and: cat[m,s](det: the[def,m,s], and: dog"
not "without asking"               "$out" "? choose"
rm -rf "$v"

# v8: induction, what the talk is about, classes of sounds, kinds, trust by topic
e=$(mktemp -d)
cp know/it.txt know/en.txt "$e/"
x="./gramma -k $e"
has "a class of sounds"            "$($x -T it "the cat sees the student")" "» il gatto vede lo studente"
has "made of another class"        "$($x -T it "the cat sees a student")" "» il gatto vede uno studente"
has "a made-up word is flagged"    "$($x -T en "il gatto rimangia il pesce")" "? coined reeats for eat+again in en"
out=$($x -T en "Il gatto dorme. Piove. Dorme.")
has "a verb with no subject"       "$out" "» it rains"
has "takes none"                   "$(echo "$out" | grep -c '^& subj')" "1"
out=$($x -T en "La bambina vede il gatto. La bambina mangia. Il gatto dorme. La bambina beve l'acqua. Dorme.")
has "the talk is about the one named most" "$out" "& subj: la bambina"

seen='Il gatto mangia. Il gatto è vivo. Il cane mangia. Il cane è vivo.'
out=$(printf '%s La bambina mangia. La bambina è viva?\n:why la bambina è viva\nLo studente mangia. Lo studente non è vivo. La bambina è viva?\n' "$seen" | $x)
has "what goes together is supposed" "$out" "& supposed: eat(subj: \$x) => alive(subj: \$x)"
has "what follows is a maybe"      "$out" "» forse sì"
has "and says it is supposed"      "$out" "» la bambina è viva <=? la bambina mangia (user)"
has "a fact against it"            "$out" "& no longer supposed: eat(subj: \$x) => alive(subj: \$x)"
has "takes the maybe away"         "$(echo "$out" | tail -n 1)" "» non lo so"
printf '%s\n' "$seen" | $x -R >/dev/null
has "a supposition is written as such" "$(cat $e/it.learned.txt)" "c? eat(subj: \$x) => alive(subj: \$x)"
has "and holds next time"          "$(printf 'La bambina mangia. La bambina è viva?\n' | $x | tail -n 1)" "» forse sì"
has "stating it settles it"        "$($x -l it -a 'c eat(subj: $x) => alive(subj: $x)')" "replaces 1 hypothesis"
has "then it is a yes"             "$(printf 'La bambina mangia. La bambina è viva?\n' | $x | tail -n 1)" "» sì"
rm -f "$e/it.memory.txt"

$x -l it -a '@trust anna 3 animal' >/dev/null
$x -l it -a 'i cat animal' >/dev/null
$x -l it -a 'i dog animal' >/dev/null
printf 'Il gatto dorme.\nLa bambina dorme.\n' | $x -R -o anna >/dev/null
out=$(printf 'Il gatto non dorme.\nLa bambina non dorme.\n' | $x -o ugo | grep '^»' | tr '\n' '|')
has "trusted on a topic"           "$out" "» ma il gatto dorme (anna)|"
has "and only on that"             "$out" "» ho capito, non più: la bambina dorme|"
rm -f "$e/it.memory.txt"
printf 'Il cane dorme.\n' | $x -R -o ugo >/dev/null
printf 'Il cane dorme.\n' | $x -R -o lia >/dev/null
has "two who agree count more"     "$(printf 'Il cane non dorme.\n' | $x -o pia | grep '^»')" "» ma il cane dorme (ugo +)"

S="il cane e il gatto e la bambina dormono"
W="sleep[pres,3,p](subj: dog[m,s](det: the[def,m,s], and: cat[m,s](det: the[def,m,s], and: girl[f,s](det: the[def,f,s]))))"
$x -l it -C "$S" -m "$W" >/dev/null
has "alike in kind too is alike"   "$($x "il gatto e il cane e la bambina mangiano")" "& like: $S"
not "other kinds in those places are not" "$($x "la bambina e il gatto e il cane mangiano")" "& like:"
rm -rf "$e"

# v9: two conditions, suppositions across roles and their strength, a sentence
# that looks at itself, exceptions of sound, trust that is learned, nobody as subject
o=$(mktemp -d)
cp know/it.txt know/en.txt "$o/"
w="./gramma -k $o"
$w -l it -a "r S = S! CONJ and:S" >/dev/null
$w -l en -a "r S = S! CONJ and:S" >/dev/null
has "the longest start wins"       "$($w -T en "la bambina vede una università")" "» the girl sees a university"
has "the class still holds"        "$($w -T en "la bambina mangia una mela")" "» the girl eats an apple"
has "nobody is said as the language says" "$($w -T en "Il gatto dorme. Piove." | tail -n 1)" "» it rains"
out=$($w -T it "The cat sleeps. It rains. It sleeps.")
has "and is read as nobody"        "$out" "» piove"
not "not as the cat"               "$out" "gatto piove"
has "while a real it is someone"   "$(echo "$out" | tail -n 1)" "» il gatto dorme"
out=$($w -T en "il gatto vede il cane e lo morde")
has "a sentence looks at itself"   "$out" "» the cat sees the dog and the cat bites the dog"
has "an object is rather an object" "$out" "& obj: il cane"

$w -l it -a 'c eat(subj: $x) & sleep(subj: $x) => alive(subj: $x)' >/dev/null
out=$(printf 'Il gatto mangia. Il gatto è vivo? Il gatto dorme. Il gatto è vivo?\n:why il gatto è vivo\n:forget il gatto mangia\nIl gatto è vivo?\n' | $w | grep '^»' | tr '\n' '|')
has "one condition is not enough"  "$out" "» ho capito|» non lo so|» ho capito|» sì|"
has "why names both"               "$out" "» il gatto è vivo <= il gatto dorme & il gatto mangia (user)"
has "without one it falls"         "$out" "» ho capito|» non lo so|"
$w -l it -r 'c eat(subj: $x) & sleep(subj: $x) => alive(subj: $x)' >/dev/null

out=$(printf 'Il gatto morde il cane. Il cane dorme. Il gatto morde la bambina. La bambina dorme. Il cane morde lo studente. Lo studente dorme?\n' | $w)
has "supposed across roles"        "$out" "& supposed: bite(obj: \$x) => sleep(subj: \$x)"
has "two examples make a maybe"    "$(echo "$out" | tail -n 1)" "» forse sì"
out=$(printf 'Il gatto mangia. Il gatto è vivo. Il cane mangia. Il cane è vivo. La bambina mangia. La bambina è viva. Lo studente mangia. Lo studente è vivo. Il pesce mangia. Il pesce è vivo?\n' | $w)
has "four make it likely"          "$(echo "$out" | tail -n 1)" "» probabilmente sì"

printf 'Il gatto dorme.\n' | $w -R -o ugo >/dev/null
has "who is proved wrong counts less" "$(printf 'Il gatto non dorme.\n' | $w -R -o lia)" "& trust: ugo 0"
has "it is written"                "$(cat $o/it.learned.txt)" "@trust ugo 0"
has "and holds next time"          "$(printf 'Il gatto dorme.\n' | $w -o ugo | grep '^»')" "» ma il gatto non dorme (lia)"
rm -rf "$o"

# v10: each half of an "and" is a fact, suppositions refined, trust by topic
# that goes both ways, a pronoun said where it could go unsaid, whole-word sounds
u=$(mktemp -d)
cp know/it.txt know/en.txt "$u/"
h="./gramma -k $u"
$h -l it -a "r S = S! CONJ and:S" >/dev/null
$h -l en -a "r S = S! CONJ and:S" >/dev/null
has "a pronoun said is someone else" "$($h -T en "il gatto vede il cane e lui fugge")" "» the cat sees the dog and the dog flees"
has "one unsaid is the same"       "$($h -T en "il gatto vede il cane e lo morde")" "» the cat sees the dog and the cat bites the dog"
has "a whole-word exception"       "$($h -T en "la bambina vede una università")" "» the girl sees a university"
out=$(printf 'Il gatto mangia e il cane dorme. Il cane dorme? Il gatto mangia e il cane non dorme?\n:memory\n' | $h)
has "each half is a fact"          "$(echo "$out" | grep '^»' | tr '\n' '|')" "» ho capito|» ho capito|» sì|» sì|» no|"
has "remembered apart"             "$out" "user: il cane dorme"

out=$(printf 'Il gatto mangia. Il gatto dorme. Il gatto è vivo. Il cane mangia. Il cane dorme. Il cane è vivo. Lo studente mangia. Lo studente non è vivo.\n' | $h -R)
has "a supposition proved wrong is refined" "$out" "& supposed instead: eat(subj: \$x) & sleep(subj: \$x) => alive(subj: \$x)"
has "and written so"               "$(cat $u/it.learned.txt)" "c? eat(subj: \$x) & sleep(subj: \$x) => alive(subj: \$x)"
not "the wrong one is gone"        "$(grep -c '^c? eat(subj: $x) => alive' $u/it.learned.txt)" "1"
has "a case against the refined one" "$(printf 'La bambina mangia. La bambina dorme. La bambina non è viva.\n' | $h)" "& no longer supposed: eat(subj: \$x) & sleep(subj: \$x) => alive(subj: \$x)"
rm -f "$u/it.memory.txt" "$u/it.learned.txt"

$h -l it -a "r S = S! CONJ and:S" >/dev/null
$h -l it -a 'i cat animal' >/dev/null
printf 'Il gatto dorme.\nLa bambina dorme.\n' | $h -R -o ugo >/dev/null
has "wrong about a kind of thing"  "$(printf 'Il gatto non dorme.\n' | $h -R -o lia)" "& trust: ugo 0 animal"
has "said right by another"        "$(printf 'La bambina dorme.\n' | $h -R -o pia)" "& trust: ugo 2"
out=$(printf 'Il gatto dorme.\nIl cane non dorme.\n' | $h -o ugo | grep '^»' | tr '\n' '|')
has "counts less on that only"     "$out" "» ma il gatto non dorme (lia)|» ho capito|"

$h -l it -a '@trust anna 5' >/dev/null
$h -l it -a 'c eat(subj: $x) & sleep(subj: $x) => bite(subj: $x, neg: not)' >/dev/null
printf 'Il cane morde.\n' | $h -R -o anna >/dev/null
out=$(printf 'Il cane mangia.\nIl cane dorme.\n' | $h -o zoe | grep '^»' | tr '\n' '|')
has "two conditions protect too"   "$out" "» ho capito|» ma il cane morde (anna)|"
$h -l it -a '@suppose 3 3' >/dev/null
not "the examples needed are declared" "$(printf 'Il pesce mangia. Il pesce è vivo. La mela mangia. La mela è viva.\n' | $h)" "& supposed"
rm -rf "$u"

printf '#gramma v9\n@lang xx\nw foo N foo\n' > "$d/xx.txt"
has "stale version refused"      "$($g foo 2>&1)" "out of date"
rm -rf "$d"
exit $fail
