// The runner supplies Chrome. Wait in real time for canvas encoding and bitmap decoding.
const {chromium}=require('playwright-core');
const {pathToFileURL}=require('node:url');
const path=require('node:path');
(async()=>{
 const browser=await chromium.launch({channel:'chrome',headless:true});
 try{
  const page=await browser.newPage({hasTouch:true,viewport:{width:900,height:900}});
  page.on('pageerror',error=>console.error(error.message));
  await page.goto(pathToFileURL(path.join(__dirname,'editor-browser.html')).href);
  await page.waitForFunction(()=>document.body.textContent.startsWith('EDITOR_BROWSER_'),null,{timeout:20000});
  const result=await page.locator('body').textContent();
  if(result!=='EDITOR_BROWSER_PASS')throw Error(result.slice(0,200));
  console.log(result);
 }finally{await browser.close();}
})().catch(error=>{console.error(error);process.exitCode=1;});
