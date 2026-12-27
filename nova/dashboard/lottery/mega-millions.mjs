import {choose} from './math.mjs';

// dp[n][k][s] counts k-subsets of 1..n summing to s. Split on whether n
// is present. Keep all prefixes so a single rank can be decoded backwards.
const maxSum=70+69+68+67+66;
const dp=Array.from({length:71},()=>Array.from({length:6},()=>new Uint32Array(maxSum+1)));
dp[0][0][0]=1;
for(let n=1;n<=70;n++){
  dp[n][0][0]=1;
  for(let k=1;k<=Math.min(n,5);k++){
    const row=dp[n][k],without=dp[n-1][k],withRest=dp[n-1][k-1];
    row.set(without);
    for(let s=n;s<=maxSum;s++)row[s]+=withRest[s-n];
  }
}

// Reflecting each ball x to 71-x pairs totals s and 355-s. Expand
// symmetrically around 177.5 until at least half of all lines are included.
const histogram=dp[70][5];
const total=choose(70,5);
let lower=178,upper=177,inside=0;
while(2*inside<total){
  lower--;
  upper++;
  inside+=histogram[lower]+histogram[upper];
}

function select(index){
  // Weight each sum by its actual number of lines, then unrank within it.
  let rank=index(inside),s=lower;
  while(rank>=histogram[s]){
    rank-=histogram[s];
    s++;
  }
  const numbers=[];
  for(let n=70,k=5;k>0;n--){
    const without=dp[n-1][k][s];
    if(rank<without)continue;
    rank-=without;
    numbers.push(n);
    s-=n;
    k--;
  }
  return numbers.reverse();
}

function profile(numbers){
  const sum=numbers.reduce((a,b)=>a+b,0);
  return {
    value:String(sum),ways:histogram[sum],
    formula:'D(70, 5, '+sum+')',
    detail:'D(n, k, s) counts sets of k numbers from 1 to n that total s. Add the sets that skip n to those that include it.',
    recurrence:'D(n,k,s) = D(n−1,k,s) + D(n−1,k−1,s−n)'
  };
}

export default {
  id:'mega-millions',name:'Mega Millions',main:70,bonus:24,label:'Mega Ball',
  days:[2,5],draw:20*60,close:19*60+45,price:5,
  method:'sum-v1',title:'Dynamic programming',stat:'Five-ball sum',event:'Same sum',
  reasoning:`The narrowest symmetric interval around 177.5 covering at least half the lines is ${lower}–${upper} (${(100*inside/total).toFixed(2)}%). The draw date selects one of the ${inside.toLocaleString('en-US')} sets in that interval. The algorithm works backward through the counts to recover its five numbers.`,
  select,profile
};
