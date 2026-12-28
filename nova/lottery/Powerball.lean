import Std

/- Powerball • independent finite checks for the December 2026 study.
   Uniformity and independence of the actual draws are assumptions. -/
namespace Powerball

structure PBOutcome where
  mains : List Nat
  powerball : Nat
  deriving DecidableEq

variable {Hist : Type}

theorem pb_count_eq_one (Ω : List PBOutcome) (unique : Ω.Nodup)
    (o : PBOutcome) (legal : o ∈ Ω) : Ω.count o = 1 := by
  rw [unique.count, if_pos legal]

theorem pb_strategy_match_count (Ω : List PBOutcome) (unique : Ω.Nodup)
    (s : Hist → PBOutcome) (h : Hist) (legal : s h ∈ Ω) :
    Ω.count (s h) = 1 := by
  rw [unique.count, if_pos legal]

theorem pb_strategy_independent (Ω : List PBOutcome) (unique : Ω.Nodup)
    (s t : Hist → PBOutcome) (h : Hist) (hs : s h ∈ Ω) (ht : t h ∈ Ω) :
    Ω.count (s h) = Ω.count (t h) := by
  rw [pb_strategy_match_count Ω unique s h hs, pb_strategy_match_count Ω unique t h ht]

-- For every selected history, list every possible next outcome once.
theorem pb_conditional_uniform (Ω : List PBOutcome) (unique : Ω.Nodup)
    (history : List Hist) (stat : Hist → Bool) (o : PBOutcome) (legal : o ∈ Ω) :
    let next := (history.filter stat).flatMap (fun _ => Ω)
    next.count o * Ω.length = next.length := by
  dsimp
  rw [List.count_flatMap, List.length_flatMap]
  simp [Function.comp_def, unique.count, legal, List.map_const', List.sum_replicate_nat]

theorem pb_coverage_count (Ω picks : List PBOutcome) (unique : Ω.Nodup)
    (distinct : picks.Nodup) (legal : ∀ x, x ∈ picks → x ∈ Ω) :
    (Ω.filter picks.contains).length = picks.length := by
  have nodup : (Ω.filter picks.contains).Nodup := List.Pairwise.filter _ unique
  apply List.Perm.length_eq
  apply List.perm_iff_count.mpr
  intro a
  rw [nodup.count, distinct.count]
  by_cases h : a ∈ picks
  · simp [h, legal a h]
  · simp [h]

theorem pb_duplicate_no_extra (Ω picks : List PBOutcome) (a : PBOutcome) (h : a ∈ picks) :
    Ω.filter (a :: picks).contains = Ω.filter picks.contains := by
  have eq : (a :: picks).contains = picks.contains := by
    funext b
    by_cases e : b = a
    · simp [e, h]
    · simp [e]
  rw [eq]

def choose (n : Nat) : Nat → Nat
  | 0 => 1
  | k+1 => choose n k * (n-k) / (k+1)

def outcomes := choose 69 5 * 26
def matched (k : Nat) := choose 5 k * choose 64 (5-k)
def lattice := [5,4,3,2,1,0].flatMap fun k => [matched k, matched k * 25]
def prizes := [5,4,3,2,1,0].flatMap fun k =>
  if k ≥ 3 then [matched k, matched k * 25] else [matched k]

theorem pb_outcomes : outcomes = 292201338 := by decide
theorem pb_tier_total : lattice.length = 12 ∧ lattice.sum = outcomes := by decide
theorem pb_prizes : prizes = [1,25,320,8000,20160,504000,416640,3176880,7624512] ∧
    prizes.sum = 11750538 := by decide

set_option maxRecDepth 10000
set_option maxHeartbeats 4000000

-- Position zero is the smallest member of this game's pool.
def pool : List Nat := [32,38,43,47,51,55,59,64,68]
def wheel : List Nat :=
  [31,103,391,171,331,307,211,301,205,181,341,121,409,481,62,
   94,158,286,230,358,426,466,460,436,248,376,110,118,203,179,
   173,213]

def bits : Nat → Nat → Nat
  | 0, _ => 0
  | k+1, n => n % 2 + bits k (n/2)

def poolDraws := (List.range (2^9)).filter (fun x => bits 9 x == 5)

theorem pb_wheel_condition : choose 9 5 = 126 ∧ choose 69 5 = 11238513 := by decide
theorem pb_wheel_tickets_valid :
    pool.length = 9 ∧ pool.Pairwise (· < ·) ∧ pool.all (fun n => 1 ≤ n && n ≤ 69) = true ∧
    wheel.length = 32 ∧ wheel.eraseDups.length = 32 ∧
    wheel.all (fun x => x < 2^9 && bits 9 x == 5) = true := by decide +kernel

theorem pb_wheel_ok :
    poolDraws.length = choose 9 5 ∧
    poolDraws.all (fun x => wheel.any (fun y => bits 9 (x &&& y) ≥ 4)) = true := by
  decide +kernel

def predictions : List PBOutcome :=
  [⟨[2,32,33,52,56], 26⟩, ⟨[11,28,51,61,69], 18⟩,
   ⟨[16,29,41,53,69], 14⟩, ⟨[7,14,37,42,48], 20⟩,
   ⟨[2,21,35,64,65], 23⟩, ⟨[10,29,33,48,55], 19⟩,
   ⟨[1,39,61,63,68], 15⟩, ⟨[3,27,44,52,64], 14⟩,
   ⟨[20,37,42,55,57], 24⟩, ⟨[12,25,41,42,67], 16⟩]

def valid (x : PBOutcome) : Bool :=
  x.mains.length == 5 && decide (x.mains.Pairwise (· < ·)) &&
  x.mains.all (fun n => 1 ≤ n && n ≤ 69) && 1 ≤ x.powerball && x.powerball ≤ 26

theorem pb_predictions_valid : predictions.all valid = true := by decide +kernel
theorem pb_predictions_nodup : predictions.Nodup := by decide +kernel
theorem pb_predictions_coverage (Ω : List PBOutcome) (unique : Ω.Nodup)
    (legal : ∀ x, x ∈ predictions → x ∈ Ω) :
    (Ω.filter predictions.contains).length = 10 := by
  rw [pb_coverage_count Ω predictions unique pb_predictions_nodup legal]
  rfl

theorem pb_bonus_pool_dominates :
    choose 69 5 < choose 70 5 ∧ choose 70 5 * 24 < outcomes ∧
    outcomes * 168 = choose 70 5 * 24 * 169 := by decide
def lower := (List.zipWith Nat.mul prizes.tail [1000000,50000,100,100,7,7,4,4]).sum
theorem pb_lower_tier_total : lower = 93466048 := by decide
theorem pb_ev_below_price : 128000000 + lower < 2*outcomes := by decide
theorem pb_breakeven : 2*outcomes = 584402676 := by decide

def multipliers : List Nat := [17,29,41,53,61]
def offsets : List Nat := [3,11,7,19,13]
theorem pb_mult_coprime :
    multipliers.all (fun a => Nat.gcd a 69 == 1) = true ∧ Nat.gcd 11 26 = 1 ∧
    Nat.lcm 69 26 = 1794 := by decide
def pbRawMain (k a b : Nat) := 1 + (k*a+b)%69
def pbRawBonus (k : Nat) := 1 + (11*k+5)%26
def insertMain (n : Nat) : List Nat → List Nat
  | [] => [n]
  | x :: xs => if n ≤ x then n :: x :: xs else x :: insertMain n xs
def pbGenMains (k : Nat) :=
  (List.zipWith (pbRawMain k) multipliers offsets).foldr insertMain []
def raw (k : Nat) : PBOutcome := ⟨pbGenMains k, pbRawBonus k⟩
def accepted : List Nat :=
  [20261244,20261248,20261250,20261260,20261265,
   20261267,20261269,20261276,20261284,20261288]
def previous : PBOutcome := ⟨[27,40,52,65,66],3⟩
def passes (x : PBOutcome) : Bool :=
  let w := x.mains
  valid x && 32 ≤ w[2]! && 120 ≤ w.sum && w.sum ≤ 240 && 14 ≤ x.powerball &&
  !((List.range 5).all (fun i => w[i]! == w[0]! + i*(w[1]!-w[0]!))) && x != previous

theorem pb_predictions_algo_props : predictions.all passes = true := by decide +kernel
theorem pb_generator_reproduces : accepted.map raw = predictions := by decide +kernel

-- Scan the first 61 candidates in order, rejecting earlier accepted lines.
def scan := (List.range 61).foldl (fun (ks : List Nat) step =>
    let k := 20261228 + step
    if passes (raw k) && !(ks.map raw).contains (raw k) then ks ++ [k] else ks) []
theorem pb_first_ten : scan = accepted := by decide +kernel

end Powerball
