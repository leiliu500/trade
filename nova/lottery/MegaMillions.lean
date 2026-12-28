import Std

/- MegaMillions • independent finite checks for the December 2026 study.
   Uniformity and independence of the actual draws are assumptions. -/
namespace MegaMillions

structure MMOutcome where
  mains : List Nat
  megaBall : Nat
  deriving DecidableEq

variable {Hist : Type}

theorem mm_count_eq_one (Ω : List MMOutcome) (unique : Ω.Nodup)
    (o : MMOutcome) (legal : o ∈ Ω) : Ω.count o = 1 := by
  rw [unique.count, if_pos legal]

theorem mm_strategy_match_count (Ω : List MMOutcome) (unique : Ω.Nodup)
    (s : Hist → MMOutcome) (h : Hist) (legal : s h ∈ Ω) :
    Ω.count (s h) = 1 := by
  rw [unique.count, if_pos legal]

theorem mm_strategy_independent (Ω : List MMOutcome) (unique : Ω.Nodup)
    (s t : Hist → MMOutcome) (h : Hist) (hs : s h ∈ Ω) (ht : t h ∈ Ω) :
    Ω.count (s h) = Ω.count (t h) := by
  rw [mm_strategy_match_count Ω unique s h hs, mm_strategy_match_count Ω unique t h ht]

-- For every selected history, list every possible next outcome once.
theorem mm_conditional_uniform (Ω : List MMOutcome) (unique : Ω.Nodup)
    (history : List Hist) (stat : Hist → Bool) (o : MMOutcome) (legal : o ∈ Ω) :
    let next := (history.filter stat).flatMap (fun _ => Ω)
    next.count o * Ω.length = next.length := by
  dsimp
  rw [List.count_flatMap, List.length_flatMap]
  simp [Function.comp_def, unique.count, legal, List.map_const', List.sum_replicate_nat]

theorem mm_coverage_count (Ω picks : List MMOutcome) (unique : Ω.Nodup)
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

theorem mm_duplicate_no_extra (Ω picks : List MMOutcome) (a : MMOutcome) (h : a ∈ picks) :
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

def outcomes := choose 70 5 * 24
def matched (k : Nat) := choose 5 k * choose 65 (5-k)
def lattice := [5,4,3,2,1,0].flatMap fun k => [matched k, matched k * 23]
def prizes := [5,4,3,2,1,0].flatMap fun k =>
  if k ≥ 3 then [matched k, matched k * 23] else [matched k]

theorem mm_outcomes : outcomes = 290472336 := by decide
theorem mm_tier_total : lattice.length = 12 ∧ lattice.sum = outcomes := by decide
theorem mm_prizes : prizes = [1,23,325,7475,20800,478400,436800,3385200,8259888] ∧
    prizes.sum = 12588912 := by decide

set_option maxRecDepth 10000
set_option maxHeartbeats 4000000

-- Position zero is the smallest member of this game's pool.
def pool : List Nat := [33,39,44,47,52,56,60,64,67,70]
def wheel : List Nat :=
  [31,103,391,171,331,307,211,301,205,181,341,121,409,481,558,
   598,666,738,796,868,936,976,647,587,563,206,182,122,124,460,
   716,436,692,248,376,632,775,541,613,681,841,817,721,286,358,
   426,466,899,794,866,188,244,901]

def bits : Nat → Nat → Nat
  | 0, _ => 0
  | k+1, n => n % 2 + bits k (n/2)

def poolDraws := (List.range (2^10)).filter (fun x => bits 10 x == 5)

theorem mm_wheel_condition : choose 10 5 = 252 ∧ choose 70 5 = 12103014 := by decide
theorem mm_wheel_tickets_valid :
    pool.length = 10 ∧ pool.Pairwise (· < ·) ∧ pool.all (fun n => 1 ≤ n && n ≤ 70) = true ∧
    wheel.length = 53 ∧ wheel.eraseDups.length = 53 ∧
    wheel.all (fun x => x < 2^10 && bits 10 x == 5) = true := by decide +kernel

theorem mm_wheel_ok :
    poolDraws.length = choose 10 5 ∧
    poolDraws.all (fun x => wheel.any (fun y => bits 10 (x &&& y) ≥ 4)) = true := by
  decide +kernel

def predictions : List MMOutcome :=
  [⟨[32,34,36,38,62], 18⟩, ⟨[33,35,37,39,63], 13⟩,
   ⟨[40,42,44,46,70], 20⟩, ⟨[32,41,43,45,64], 15⟩,
   ⟨[33,47,49,51,65], 22⟩, ⟨[34,48,50,52,66], 17⟩,
   ⟨[35,53,55,57,67], 24⟩, ⟨[36,54,56,58,68], 19⟩,
   ⟨[37,39,59,61,69], 14⟩, ⟨[38,40,42,60,68], 21⟩]

def valid (x : MMOutcome) : Bool :=
  x.mains.length == 5 && decide (x.mains.Pairwise (· < ·)) &&
  x.mains.all (fun n => 1 ≤ n && n ≤ 70) && 1 ≤ x.megaBall && x.megaBall ≤ 24

theorem mm_predictions_valid : predictions.all valid = true := by decide +kernel
theorem mm_predictions_nodup : predictions.Nodup := by decide +kernel
theorem mm_predictions_coverage (Ω : List MMOutcome) (unique : Ω.Nodup)
    (legal : ∀ x, x ∈ predictions → x ∈ Ω) :
    (Ω.filter predictions.contains).length = 10 := by
  rw [mm_coverage_count Ω predictions unique mm_predictions_nodup legal]
  rfl

def base := (List.zipWith Nat.mul prizes.tail [1000000,10000,500,200,10,10,7,5]).sum
def floorPermille := 2*469 + 3*312 + 4*125 + 5*62 + 10*31
def ceilingPermille := 2*470 + 3*313 + 4*126 + 5*63 + 10*32
theorem mm_lower_tier_total : base = 108295340 := by decide
theorem mm_multiplier_lower : floorPermille = 2994 := by decide
theorem mm_multiplier_upper : ceilingPermille = 3018 := by decide
theorem mm_ev_below_price : 100000000 + base < 5*outcomes := by decide
theorem mm_ev_below_price_with_multiplier :
    100000000*1000 + base*ceilingPermille < 5*outcomes*1000 := by decide
theorem mm_breakeven : 5*outcomes = 1452361680 := by decide
theorem mm_high_field : choose 39 5 = 575757 := by decide

-- Span d has 39-d choices of endpoints. Leave gaps at both ends and
-- remove two separating spaces from the three interior choices.
theorem mm_candidate_sum :
    ((List.range 9).map (fun i => (9-i) * choose (25+i) 3)).sum = 145002 := by decide

def high (x : MMOutcome) : Bool :=
  x.mains.all (fun n => 32 ≤ n) && decide (x.mains.Pairwise (fun a b => a+2 ≤ b)) &&
  x.mains[0]! + 30 ≤ x.mains[4]! && x.megaBall ≥ 13

theorem mm_predictions_algo_props :
    predictions.all high = true ∧
    predictions.map MMOutcome.megaBall = (List.range 10).map (fun i => 13 + (7*i+5)%12) := by
  decide +kernel

def fours := predictions.flatMap fun x => x.mains.map fun n => x.mains.erase n
theorem mm_predictions_four_coverage : fours.length = 50 ∧ fours.eraseDups.length = 50 := by
  decide +kernel

end MegaMillions
